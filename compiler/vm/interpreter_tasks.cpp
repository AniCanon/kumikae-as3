#include "interpreter.h"

#include "async_protocol.h"
#include "async_debug.h"
#include "task_scheduler.h"

#include <cmath>
#include <chrono>
#include <thread>

namespace kas3 {
namespace vm {

using namespace ir::async_protocol;

Slot Interpreter::cancelled_value() {
	for (uint32_t i = 0; i < module_.classes.size(); ++i) {
		if (ir::async_protocol::is_cancelled(module_.classes[i])) {
			if (Object *token = object_new(library_, i)) return any::object(token);
			break;
		}
	}
	return any::undefined();
}

TaskScheduler &Interpreter::task_scheduler() {
	if (!tasks_) {
		tasks_ = std::make_unique<TaskScheduler>(*this);
		last_task_tick_ = host_.clock.elapsed();
	}
	return *tasks_;
}

void Interpreter::cancel_task(Object *p_task) {
	task_scheduler().cancel(p_task);
}

void Interpreter::settle_task(Object *p_task, bool p_failed, Slot p_value) {
	task_scheduler().settle(p_task, p_failed, p_value);
}

void Interpreter::finish_standalone_tasks(bool p_advance_time) {
	for (;;) {
		double delay = next_task_delay();
		if (delay < 0 && !has_jobs() && heap_.iterators.available()) {
			collect(); // An abandoned iterator and its owner can hold each other.
			delay = next_task_delay();
		}
		if (p_advance_time && delay >= 0 && !has_jobs() && !has_open_mailboxes()) {
			task_scheduler().drain(delay);
			continue;
		}
		if (has_jobs()) delay = delay < 0 ? 0.001 : std::min(delay, 0.001);
		if (delay < 0) break;
		if (delay > 0) std::this_thread::sleep_for(std::chrono::duration<double>(delay));
		drain_workers();
		drain_tasks();
	}
}

void Interpreter::resume_tasks() {
	if (tasks_) tasks_->resume();
}

void Interpreter::drain_tasks(double p_time_scale) {
	if (!tasks_ && !heap_.iterators.pending()) return;
	auto &scheduler = task_scheduler();
	const double now = host_.clock.elapsed();
	const double seconds = (now - last_task_tick_) * 0.001 * p_time_scale;
	last_task_tick_ = now;
	scheduler.drain(seconds);
}

double Interpreter::next_task_delay() const {
	if (heap_.iterators.pending()) return 0;
	return tasks_ ? tasks_->next_delay() : -1;
}

void Interpreter::task_op(const ir::Function &p_function, const ir::Instruction &p_in) {
	using ir::Kind;
	using ir::Op;
	if (isolated_) {
		raise(module_.error_class, "A worker cannot start an asynchronous operation.");
		return;
	}
	Slot *r = stack_.data() + frames_.back().base;
	const bool signal_read = p_in.op == Op::TaskSignalRead;
	const bool reads = signal_read || p_in.op == Op::TaskRead || p_in.op == Op::TaskWait || p_in.op == Op::TaskWaitScoped;
	auto task_at = [&](uint32_t index) -> Object * {
		auto *object = static_cast<Object *>(r[index].p);
		if (object && p_function.registers[index] == Kind::Obj) {
			const auto &fields = module_.classes[object->klass].fields;
			if (fields.size() > ERROR && fields[STATUS].kind == Kind::I32 && fields[ERROR].kind == Kind::Any) return object;
		}
		raise(module_.type_error_class, "Expected a Task.");
		return nullptr;
	};
	Object *task = task_at(reads ? p_in.b : p_in.a);
	const bool has_child = reads && !signal_read && p_in.c != ir::NONE;
	Object *child = task && has_child ? task_at(p_in.c) : nullptr;
	if (!task || (has_child && !child)) return;
	if (p_in.op == Op::TaskRead && !child) {
		if (tasks_ && tasks_->take_cancellation(task)) {
			pending_ = cancelled_value();
			failing_ = true;
		}
		return;
	}
	task_scheduler();
	switch (p_in.op) {
		case Op::TaskSignalWait: case Op::TaskSignalRead: {
			const auto &fields = module_.classes[task->klass].fields;
			if (p_in.c >= fields.size() || p_in.c <= SIGNAL_INDEX || fields[SIGNAL_INDEX].name != "$signalIndex" ||
					fields[p_in.c].name.compare(0, 7, "$signal") != 0) {
				raise(module_.type_error_class, "Invalid signal frame.");
				break;
			}
			const auto kind = fields[p_in.c].kind;
			if (tasks_->take_cancellation(task)) {
				pending_ = cancelled_value();
				failing_ = true;
			} else if (!signal_read) {
				if (!tasks_->start_frame_signal(task, r[p_in.b].p, p_in.c)) raise(module_.type_error_class, "Cannot await this signal.");
				break;
			} else if (own_field(task, ERROR).bits) {
				pending_ = share(Kind::Any, own_field(task, ERROR));
				failing_ = true;
				AsyncDebug(*this).propagate(task, task, pending_);
			} else if (p_in.a != ir::NONE) {
				if (p_function.registers[p_in.a] != kind) raise(module_.type_error_class, "Unexpected signal result type.");
				else put(kind, r[p_in.a], share(kind, own_field(task, p_in.c)));
			}
			set_field(task, ERROR, {});
			set_field(task, p_in.c, {});
		} break;
		case Op::TaskWait: case Op::TaskWaitScoped:
			r[p_in.a].bits = 0;
			r[p_in.a].b = tasks_->wait(task, child, 0, p_in.op == Op::TaskWaitScoped);
			break;
		case Op::TaskRead:
			if (tasks_->take_cancellation(task)) {
				pending_ = cancelled_value();
				failing_ = true;
			} else if (own_field(child, STATUS).i == FAILED) {
				tasks_->observed(child);
				AsyncDebug(*this).propagate(task, child, own_field(child, ERROR));
				pending_ = share(Kind::Any, own_field(child, ERROR));
				failing_ = true;
			} else if (own_field(child, STATUS).i != FULFILLED) {
				raise(module_.error_class, "The awaited task has not completed.");
			} else if (p_in.a != ir::NONE) {
				const auto kind = p_function.registers[p_in.a];
				if (kind != module_.classes[child->klass].fields[RESULT].kind) raise(module_.type_error_class, "Unexpected task result type.");
				else put(kind, r[p_in.a], share(kind, own_field(child, RESULT)));
			}
			break;
		case Op::TaskComplete:
			if (p_in.b != ir::NONE && p_function.registers[p_in.b] != module_.classes[task->klass].fields[RESULT].kind) {
				raise(module_.type_error_class, "Unexpected task result type.");
				break;
			}
			tasks_->settle(task, false, p_in.b == ir::NONE ? Slot{} : r[p_in.b]);
			break;
		case Op::TaskFail:
			tasks_->settle(task, true, r[p_in.b]);
			break;
		case Op::TaskOwn:
			tasks_->own(task, static_cast<Object *>(r[p_in.b].p));
			break;
		case Op::TaskSignal:
			if (host_.source.await_signal(*this, task, r[p_in.b].p)) tasks_->signal(task);
			else raise(module_.type_error_class, "Cannot await this signal.");
			break;
		case Op::TaskAll: case Op::TaskAny:
			if (!tasks_->groups().start(task, static_cast<Vector *>(r[p_in.b].p), p_in.op == Op::TaskAny))
				raise(module_.type_error_class, "Invalid task group.");
			break;
		case Op::TaskDelay:
			if (!std::isfinite(r[p_in.b].d)) raise(module_.range_error_class, "Task.delay requires a finite duration.");
			else {
				if (!tasks_->has_timers()) last_task_tick_ = host_.clock.elapsed();
				tasks_->delay(task, r[p_in.b].d);
			}
			break;
		default:
			tasks_->cancel(task);
	}
}

} // namespace vm
} // namespace kas3
