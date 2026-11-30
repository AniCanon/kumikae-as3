#include "task_scheduler.h"

#include "async_protocol.h"
#include "async_debug.h"
#include "interpreter.h"
#include "jobs.h"

#include <algorithm>

namespace kas3 {
namespace vm {

using namespace ir::async_protocol;

TaskScheduler::~TaskScheduler() {
	for (const auto &entry : parents_) vm_.release_object(entry.first);
	for (const auto &wait : frame_signals_) {
		vm_.heap().collector.unpark_root(wait.frame);
		vm_.host_.source.drop_signal_wait(wait.frame);
		vm_.release_object(wait.frame);
	}
	for (Object *signal : signals_) {
		vm_.host_.source.drop_signal_wait(signal);
		vm_.release_object(signal);
	}
	for (const auto &owner : owners_) for (auto *frame : owner.frames) vm_.release_object(frame);
	for (const auto &[parent, wait] : waiting_) {
		vm_.release_object(parent);
		vm_.release_object(wait.child);
	}
	for (const auto &[time, task] : timers_) vm_.release_object(task);
	for (Object *task : cancellations_) vm_.release_object(task);
	for (Object *task : ready_) vm_.release_object(task);
}

bool TaskScheduler::wait(Object *p_parent, Object *p_child, uint32_t p_line, bool p_scoped) {
	if (own_field(p_child, STATUS).i != PENDING) return true;
	if (cancellation_requested(p_parent)) {
		if (p_scoped) child(p_parent, p_child);
		return true;
	}
	auto &list = waiters_[p_child];
	waiting_.emplace(p_parent, Wait{ p_child, list.last, nullptr, p_line ? p_line : AsyncDebug(vm_).line(), p_scoped });
	if (list.last) waiting_.at(list.last).next = p_parent;
	else list.first = p_parent;
	list.last = p_parent;
	retain(p_child);
	retain(p_parent);
	return false;
}

void TaskScheduler::detach_wait(Object *p_parent, const Wait &p_wait) {
	auto it = waiters_.find(p_wait.child);
	auto &list = it->second;
	if (p_wait.previous) waiting_.at(p_wait.previous).next = p_wait.next;
	else list.first = p_wait.next;
	if (p_wait.next) waiting_.at(p_wait.next).previous = p_wait.previous;
	else list.last = p_wait.previous;
	if (!list.first) {
		waiters_.erase(it);
		if (signals_.count(p_wait.child)) cancel(p_wait.child);
	}
	// A catch can go on running after being cancelled. The unfinished child stays in that scope
	// until the parent actually returns, just like a child held in a local variable.
	if (p_wait.scoped) child(p_parent, p_wait.child);
	vm_.release_object(p_wait.child);
}

void TaskScheduler::remove_timer(Object *p_task) {
	auto it = alarms_.find(p_task);
	if (it == alarms_.end()) return;
	timers_.erase(it->second);
	alarms_.erase(it);
	vm_.release_object(p_task);
}

uint64_t TaskScheduler::order(Object *p_task) const {
	const auto &fields = vm_.module().classes[p_task->klass].fields;
	return fields.size() > COMPLETION_ORDER && fields[COMPLETION_ORDER].name == "$completedAt"
			? own_field(p_task, COMPLETION_ORDER).bits : 0;
}

void TaskScheduler::settle(Object *p_task, bool p_failed, Slot p_value, AsyncFailure *p_origin) {
	if (own_field(p_task, STATUS).i != PENDING) return;
	const uint32_t slot = p_failed ? ERROR : RESULT;
	const auto kind = vm_.module().classes[p_task->klass].fields[slot].kind;
	vm_.set_field(p_task, slot, vm_.heap().share(kind, p_value));
	own_field(p_task, STATUS).i = p_failed ? FAILED : FULFILLED;
	const auto &fields = vm_.module().classes[p_task->klass].fields;
	if (fields.size() > COMPLETION_ORDER && fields[COMPLETION_ORDER].name == "$completedAt") {
		own_field(p_task, COMPLETION_ORDER).bits = ++completed_order_;
	}
	if (p_failed) remember_failure(p_task, p_value, p_origin);
	escape(p_task);
	end_scope(p_task);
	vm_.heap_.task_cancellations.erase(p_task);
	forget_owner(p_task);
	if (signals_.erase(p_task)) vm_.release_object(p_task);
	streams_.notify(p_task);
	groups_.notify(p_task);
	auto it = waiters_.find(p_task);
	if (it == waiters_.end()) return;
	for (Object *parent = it->second.first; parent;) {
		auto removed = waiting_.extract(parent);
		ready_.push_back(parent); // Transfer the waiting list's reference to the ready queue.
		vm_.release_object(p_task);
		parent = removed.mapped().next;
	}
	waiters_.erase(it);
}

void TaskScheduler::signal(Object *p_task) {
	if (signals_.insert(p_task).second) retain(p_task);
}

void TaskScheduler::delay(Object *p_task, double p_seconds) {
	retain(p_task);
	alarms_[p_task] = timers_.emplace(time_ + std::max(0.0, p_seconds), p_task);
}

bool TaskScheduler::cancellation_requested(Object *p_task) const {
	return vm_.heap_.task_cancellations.count(p_task) != 0;
}

bool TaskScheduler::take_cancellation(Object *p_task) {
	if (!vm_.heap_.task_cancellations.erase(p_task)) return false;
	if (vm_.module().classes[p_task->klass].fields.size() > COMPLETION_ORDER) own_field(p_task, COMPLETION_ORDER).bits = 0;
	return true;
}

bool TaskScheduler::mark_cancelled(Object *p_task) {
	if (own_field(p_task, STATUS).i != PENDING || !vm_.heap_.task_cancellations.insert(p_task).second) return false;
	// A pending task has no completion order yet. Its inline await checks this slot.
	if (vm_.module().classes[p_task->klass].fields.size() > COMPLETION_ORDER) own_field(p_task, COMPLETION_ORDER).bits = 1;
	return true;
}

void TaskScheduler::cancel(Object *p_task) {
	if (mark_cancelled(p_task)) {
		retain(p_task); // Cancelling a range can release the last external owner of its aggregate Task.
		if (vm_.jobs_) vm_.jobs_->cancel(p_task);
		cancellations_.push_back(p_task);
	}
}

void TaskScheduler::cancel_now(Object *p_task) {
	if (!cancellation_requested(p_task)) return; // A synchronous await already consumed this request.
	if (own_field(p_task, STATUS).i != PENDING) {
		vm_.heap_.task_cancellations.erase(p_task);
		return;
	}
	if (has_frame_signal(p_task)) {
		vm_.host_.source.drop_signal_wait(p_task);
		remove_frame_signal(p_task);
		ready_.push_back(p_task); // The ready queue takes the registration's reference.
		return;
	}
	auto waiting = waiting_.find(p_task);
	if (waiting != waiting_.end()) {
		detach_wait(p_task, waiting->second);
		waiting_.erase(waiting);
		ready_.push_back(p_task); // TaskRead in the resumed frame delivers Cancelled and runs finally.
	} else if (vm_.module().classes[p_task->klass].name.compare(0, 6, "$task:") != 0) {
		groups_.cancel(p_task);
		vm_.host_.source.drop_signal_wait(p_task);
		remove_timer(p_task);
		Slot exception = vm_.cancelled_value();
		settle(p_task, true, exception);
		vm_.discard(ir::Kind::Any, exception);
		vm_.heap_.task_cancellations.erase(p_task);
	}
}

void TaskScheduler::drain(double p_seconds) {
	if (draining_) return;
	draining_ = true;
	time_ += std::max(0.0, p_seconds);
	if (vm_.heap().iterators.pending()) vm_.heap().iterators.drain(vm_);
	while (!cancellations_.empty()) {
		Object *task = cancellations_.front();
		cancellations_.pop_front();
		cancel_now(task);
		vm_.release_object(task);
	}
	while (!timers_.empty() && timers_.begin()->first <= time_) {
		Object *task = timers_.begin()->second;
		settle(task, false, {});
		remove_timer(task);
	}
	resume_ready();
	draining_ = false;
}

void TaskScheduler::resume() {
	if (draining_) return;
	draining_ = true;
	resume_ready();
	draining_ = false;
}

void TaskScheduler::resume_ready() {
	while (!ready_.empty()) {
		Slot frame;
		frame.p = ready_.front();
		ready_.pop_front();
		auto *task = static_cast<Object *>(frame.p);
		const auto &methods = vm_.module().classes[task->klass].methods;
		if (RESUME < methods.size()) vm_.call(methods[RESUME], &frame, 1, nullptr, task);
		vm_.release_object(task);
	}
}

double TaskScheduler::next_delay() const {
	if (!ready_.empty() || !cancellations_.empty()) return 0;
	return timers_.empty() ? -1 : std::max(0.0, timers_.begin()->first - time_);
}

} // namespace vm
} // namespace kas3
