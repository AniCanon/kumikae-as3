#include "async_debug.h"

#include "async_protocol.h"
#include "interpreter.h"
#include "jobs.h"
#include "source_function.h"
#include "stream_protocol.h"
#include "task_scheduler.h"

#include <algorithm>

namespace kas3::vm {

Object *AsyncDebug::activation_at(size_t p_frame) const {
	const auto &frame = vm_.frames_[p_frame];
	const auto &fn = vm_.module_.functions[frame.function];
	// A stream starts a new pull Task after each yield. Its producer is the stable identity across pulls.
	Slot generator{};
	ir::Kind kind;
	if (vm_.local_at(p_frame, ir::async_protocol::DEBUG_GENERATOR, &generator, &kind)) {
		return static_cast<Object *>(generator.p);
	}
	return ir::async_resume(fn.name) && fn.parameters ? static_cast<Object *>(vm_.stack_[frame.base].p) : nullptr;
}

bool AsyncDebug::returned(Object *p_frame, bool p_step_out) const {
	const auto &type = vm_.module_.classes[p_frame->klass];
	const bool stream = type.name.compare(0, 8, "$stream:") == 0;
	if (!stream && type.name.compare(0, 10, "$sequence:") != 0) {
		return own_field(p_frame, ir::async_protocol::STATUS).i != ir::async_protocol::PENDING;
	}
	if (p_frame->references == 1) return true; // Only the debugger still holds an abandoned producer.
	const auto state = vm_.module_.classes[type.base].fields.size();
	if (field(type, p_frame, state).i != -1) return p_step_out; // Yielded to the consumer, ready for a later pull.
	if (stream) {
		auto *pull = static_cast<Object *>(own_field(p_frame, ir::stream_protocol::ACTIVE).p);
		if (pull && own_field(pull, ir::async_protocol::STATUS).i == ir::async_protocol::PENDING) return false;
	}
	return true;
}

uint32_t AsyncDebug::line() const {
	if (vm_.frames_.empty()) return 0;
	if (vm_.native_) {
		if (const auto line = vm_.native_->async_line(vm_.frames_.back().function)) return line;
	}
	return static_cast<uint32_t>(vm_.line_at(vm_.frames_.size() - 1));
}

std::string AsyncDebug::site(Object *p_task, uint32_t p_line) const {
	const auto &type = vm_.module_.classes[p_task->klass];
	const auto &fn = vm_.module_.functions[type.methods[ir::async_protocol::RESUME]];
	const auto file = fn.file < vm_.module_.files.size() ? vm_.module_.files[fn.file] : "?";
	return std::string(ir::source_function(fn.name)) + "()[" + file + ":" + std::to_string(p_line) + "]";
}

Object *AsyncDebug::context() const {
	if (vm_.native_) {
		if (auto *task = vm_.native_->async_context()) return task;
	}
	for (auto at = vm_.frames_.rbegin(); at != vm_.frames_.rend(); ++at) {
		const auto &fn = vm_.module_.functions[at->function];
		if (ir::async_resume(fn.name) && fn.parameters) return static_cast<Object *>(vm_.stack_[at->base].p);
	}
	return nullptr;
}

void AsyncDebug::propagate(Object *p_parent, Object *p_child, Slot p_error) {
	auto &failures = vm_.heap_.task_failures;
	if (failures) {
		const auto original = failures->causes.find(p_child);
		if (original != failures->causes.end()) {
			// Use the actual exception flow. A catch may throw an equal string or number later from a
			// different source, while an implicit finally rethrow must keep this exact failure.
			AsyncFailure report = original->second;
			report.trace += "\tawaited at " + site(p_parent, line()) + "\n";
			if (vm_.native_) {
				vm_.native_->await_failure(std::move(report));
			} else {
				vm_.thrown_at_ = { std::move(report.function), std::move(report.file), report.line, vm_.frames_.back().function };
				vm_.trace_ = std::move(report.trace);
				vm_.trace_lines_ = static_cast<size_t>(std::count(vm_.trace_.begin(), vm_.trace_.end(), '\n'));
				vm_.frames_.back().traced = true;
			}
			return;
		}
	}
	if (any::tag(p_error) != AnyTag::Object) return;
	auto *error = static_cast<Object *>(any::pointer(p_error));
	if (!vm_.is_class(error, vm_.module_.error_class)) return;
	if (!failures) failures = std::make_unique<TaskFailures>(vm_.host_.output);
	const auto *inherited = failures->trace(p_child, error);
	auto *original = static_cast<Str *>(own_field(error, ir::ERROR_STACK).p);
	AsyncFailure report = inherited ? *inherited : AsyncFailure{};
	if (!inherited) report.trace = original ? std::string(original->view()) : vm_.error_heading(error);
	report.trace += "\n\tawaited at " + site(p_parent, line());
	failures->record(p_parent, error, std::move(report));
}

Str *AsyncDebug::stack(Object *p_error) const {
	if (!p_error) { vm_.raise_null(); return nullptr; }
	if (ir::async_protocol::is_cancelled(vm_.module_.classes[p_error->klass])) {
		std::string text = "Cancelled";
		if (vm_.native_) vm_.native_->append_debug_stack(text);
		else {
			ir::SourceStack stack;
			for (size_t i = vm_.frames_.size(), n = 0; i && n < Interpreter::MAX_TRACE;) {
				const auto &frame = vm_.frames_[--i];
				if (!stack.shows(vm_.module_.functions[frame.function].name)) continue;
				text += "\n" + vm_.site(frame);
				++n;
			}
		}
		return new_string(text);
	}
	if (!vm_.is_class(p_error, vm_.module_.error_class)) {
		vm_.raise(vm_.module_.type_error_class, "Expected an Error.");
		return nullptr;
	}
	if (auto &failures = vm_.heap_.task_failures) {
		if (auto *trace = failures->trace(context(), p_error)) return new_string(trace->trace);
	}
	auto *original = static_cast<Str *>(own_field(p_error, ir::ERROR_STACK).p);
	retain(original);
	return original;
}

AsyncCounts AsyncDebug::counts() const {
	AsyncCounts counts;
	if (auto &tasks = vm_.tasks_) {
		counts.waiting = tasks->waiting_.size() + tasks->frame_signals_.size();
		counts.timers = tasks->timers_.size();
	}
	if (vm_.jobs_) counts.jobs = vm_.jobs_->running();
	return counts;
}

std::vector<AsyncWait> AsyncDebug::suspended() const {
	std::vector<AsyncWait> lines;
	if (!vm_.tasks_) return lines;
	const auto &tasks = *vm_.tasks_;
	for (const auto &[parent, wait] : tasks.waiting_) {
		const auto &child = vm_.module_.classes[wait.child->klass];
		std::string reason;
		if (tasks.alarms_.count(wait.child)) reason = "timer";
		else if (tasks.signals_.count(wait.child)) reason = "signal";
		else if (tasks.groups_.contains(wait.child)) reason = "task group";
		else if (vm_.jobs_ && vm_.jobs_->contains(wait.child)) reason = "worker job";
		else if (tasks.streams_.waiting_signal(wait.child)) reason = "signal stream";
		else reason = std::string(ir::source_function(child.name));
		lines.push_back({ parent, site(parent, wait.line) + " waiting for " + reason });
	}
	for (const auto &wait : tasks.frame_signals_) lines.push_back({ wait.frame, site(wait.frame, wait.line) + " waiting for signal" });
	std::sort(lines.begin(), lines.end(), [](const AsyncWait &a, const AsyncWait &b) { return a.description < b.description; });
	return lines;
}

std::vector<std::string> AsyncDebug::waits() const {
	std::vector<std::string> lines;
	for (auto &wait : suspended()) lines.push_back(std::move(wait.description));
	return lines;
}

} // namespace kas3::vm
