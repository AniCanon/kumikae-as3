#include "async_protocol.h"
#include "interpreter.h"
#include "task_scheduler.h"

namespace kas3 {
namespace vm {

TaskFailures &Interpreter::failure_records() {
	if (!heap_.task_failures) heap_.task_failures = std::make_unique<TaskFailures>(host_.output);
	return *heap_.task_failures;
}

void TaskScheduler::remember_failure(Object *p_task, Slot p_value, AsyncFailure *p_origin) {
	auto *error = any::tag(p_value) == AnyTag::Object ? static_cast<Object *>(any::pointer(p_value)) : nullptr;
	if (error && ir::async_protocol::is_cancelled(vm_.module_.classes[error->klass])) return;
	auto &failures = vm_.heap_.task_failures;
	if (!failures) failures = std::make_unique<TaskFailures>(vm_.host_.output);
	const bool source_error = error && vm_.is_class(error, vm_.module_.error_class);
	const auto *inherited = source_error ? failures->trace(p_task, error) : nullptr;
	AsyncFailure report = p_origin ? std::move(*p_origin) : vm_.native_ ? vm_.native_->take_async_failure(p_value) : std::exchange(caught_failure, {});
	if (!source_error) {
		auto [saved, inserted] = failures->causes.try_emplace(p_task, report);
		if (!inserted) report = saved->second; // Task.all and Task.results carry the failing child's origin.
	}
	if (inherited) {
		report = *inherited;
	} else {
		Str *original = source_error ? static_cast<Str *>(own_field(error, ir::ERROR_STACK).p) : nullptr;
		if (original) {
			report.trace = original->view();
		} else {
			if (!report.trace.empty() && report.trace.back() == '\n') report.trace.pop_back();
			if (report.trace.empty() && !vm_.frames_.empty()) report.trace = vm_.site(vm_.frames_.back());
			std::string heading = source_error ? vm_.error_heading(error) : error ? vm_.module_.classes[error->klass].name
					: any::text(p_value).value_or("An asynchronous operation failed.");
			report.trace = report.trace.empty() ? heading : heading + "\n" + report.trace;
		}
		if (source_error) failures->record(p_task, error, report);
	}
	failures->pending.emplace(p_task, std::move(report));
}

void TaskScheduler::inherit_failure(Object *p_target, Object *p_child, Slot p_error) {
	auto &failures = vm_.heap_.task_failures;
	if (!failures) return;
	if (auto source = failures->causes.find(p_child); source != failures->causes.end()) {
		AsyncFailure copy = source->second;
		failures->causes.insert_or_assign(p_target, std::move(copy));
		return;
	}
	if (any::tag(p_error) != AnyTag::Object) return;
	auto *error = static_cast<Object *>(any::pointer(p_error));
	if (const auto *source = failures->trace(p_child, error)) {
		AsyncFailure copy = *source;
		failures->record(p_target, error, std::move(copy));
	}
}

void TaskScheduler::observed(Object *p_task) {
	if (vm_.heap_.task_failures) vm_.heap_.task_failures->pending.erase(p_task);
}

} // namespace vm
} // namespace kas3
