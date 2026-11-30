#include "reload.h"

#include "async_protocol.h"
#include "task_scheduler.h"

#include <algorithm>

namespace kas3 {
namespace vm {

using namespace ir::async_protocol;

uint64_t Reload::next_completion_order() {
	auto &order = to_.task_scheduler().completed_order_;
	if (from_.tasks_) order = std::max(order, from_.tasks_->completed_order_);
	return ++order;
}

bool Reload::tasks() {
	if (!prepare_workers()) return false;
	if (!from_.tasks_) return true;
	const TaskScheduler &old = *from_.tasks_;
	auto &fresh = to_.task_scheduler();
	fresh.time_ = old.time_;
	fresh.completed_order_ = std::max(fresh.completed_order_, old.completed_order_);
	to_.last_task_tick_ = from_.last_task_tick_;
	// moved_ owns a reference for the duration of the reload. Queues take separate references.
	auto borrow = [&](Object *original) -> Object * {
		Object *moved = object(original);
		if (moved) to_.release_object(moved);
		return moved;
	};
	for (const auto &[due, original] : old.timers_) {
		if (Object *task = borrow(original)) fresh.delay(task, due - old.time_);
	}
	for (const auto &[child, waiters] : old.waiters_) {
		Object *dependency = borrow(child);
		if (!dependency) continue;
		for (Object *original = waiters.first; original;) {
			const auto &wait = old.waiting_.at(original);
			Object *parent = borrow(original);
			if (parent && own_field(parent, STATUS).i == PENDING) {
				if (fresh.wait(parent, dependency, wait.line, wait.scoped)) {
					retain(parent);
					fresh.ready_.push_back(parent);
				}
			} else if (wait.scoped) {
				fresh.cancel(dependency); // An edited parent's implicit scope was dropped.
			}
			original = wait.next;
		}
	}
	for (Object *original : old.ready_) {
		if (Object *parent = borrow(original); parent && own_field(parent, STATUS).i == PENDING) {
			retain(parent);
			fresh.ready_.push_back(parent);
		}
	}
	for (Object *original : old.cancellations_) {
		if (Object *pending = borrow(original)) fresh.cancel(pending);
	}
	for (const auto &owner : old.owners_) {
		if (owner.frames.empty()) continue;
		Object *node = borrow(owner.node);
		for (Object *original : owner.frames) {
			if (Object *frame = borrow(original); frame && own_field(frame, STATUS).i == PENDING) fresh.own(frame, node);
		}
	}
	for (const auto &[original, parent] : old.parents_) {
		auto *child = borrow(original);
		auto *scope = borrow(parent);
		if (!child || !scope || own_field(child, STATUS).i != PENDING) continue;
		const auto &type = to_.module_.classes[scope->klass];
		const bool stream = from_.module_.classes[parent->klass].name.find("$stream:") == 0;
		if (stream ? type.name.find("$stream:") == 0 : own_field(scope, STATUS).i == PENDING) fresh.child(scope, child);
		else fresh.cancel(child); // An edited async body became a settled Cancelled task.
	}
	auto &groups = fresh.groups_;
	for (const auto &[original, group] : old.groups_.groups_) {
		Object *task = object(original);
		if (!task) continue;
		TaskGroups::Group next{ {}, static_cast<Vector *>(object(group.values)), group.remaining, group.first };
		for (Object *child : group.children) next.children.push_back(object(child));
		groups.groups_.emplace(task, std::move(next));
	}
	if (!missing_.empty()) return false;
	std::vector<Object *> completed;
	for (const auto &[old_child, old_list] : old.groups_.interests_) {
		Object *child = borrow(old_child);
		auto &list = groups.interests_[child];
		old_list.each([&](const auto &watch) { list.add({ borrow(watch.group), watch.index }); });
		if (own_field(child, STATUS).i != PENDING) completed.push_back(child);
	}
	for (auto *child : completed) groups.notify(child);
	for (const auto &[stream, owner] : old.streams_.owners_) {
		auto *target = borrow(stream);
		if (target && to_.module_.classes[target->klass].name.find("Stream.<") != 0) fresh.streams_.own(target, borrow(owner));
	}
	for (const auto &[original, watches] : old.streams_.interests_) {
		auto *child = borrow(original);
		if (!child) continue;
		auto &listeners = fresh.streams_.interests_[child];
		for (auto *stream : watches) {
			if (auto *target = object(stream)) listeners.push_back(target);
		}
		if (own_field(child, STATUS).i != PENDING) fresh.streams_.notify(child);
	}
	for (auto *stream : old.streams_.signals_) borrow(stream);
	for (const auto &wait : old.frame_signals_) borrow(wait.frame);
	for (auto *signal : old.signals_) borrow(signal); // Rebind the live connection only after validation.
	return missing_.empty();
}

void Reload::cancel_jobs() {
	if (!from_.has_jobs()) return;
	const size_t previous = from_.tasks_ ? from_.tasks_->cancellations_.size() : 0;
	from_.cancel_jobs_for_reload(); // Interrupt and join only after validation succeeds.
	if (!from_.tasks_) return;
	const auto &cancelled = from_.tasks_->cancellations_;
	for (size_t i = previous; i < cancelled.size(); ++i) {
		// The old executor may have been the only owner of an abandoned job. Everything
		// visible to a script or awaited by a task already has a counterpart.
		auto moved = moved_.find(cancelled[i]);
		if (moved != moved_.end()) to_.cancel_task(moved->second);
	}
}

void Reload::commit_task_waits() {
	commit_workers();
	if (!from_.tasks_) return;
	auto &old = *from_.tasks_;
	auto &fresh = to_.task_scheduler();
	for (const auto &wait : old.frame_signals_) {
		Object *target = moved_.at(wait.frame);
		if (own_field(target, STATUS).i == PENDING) {
			from_.host_.source.move_signal_wait(wait.frame, to_, target);
			fresh.add_frame_signal(target, wait.field, wait.line);
		} else {
			from_.host_.source.drop_signal_wait(wait.frame); // Its source or suspension point changed.
		}
		from_.heap_.collector.unpark_root(wait.frame);
		from_.release_object(wait.frame);
	}
	old.frame_signals_.clear();
	for (Object *signal : old.signals_) {
		Object *target = moved_.at(signal);
		from_.host_.source.move_signal_wait(signal, to_, target);
		fresh.signal(target);
		from_.release_object(signal);
	}
	old.signals_.clear();
	for (Object *stream : old.streams_.signals_) {
		Object *target = moved_.at(stream);
		from_.host_.source.move_signal_wait(stream, to_, target);
		retain(target);
		fresh.streams_.signals_.insert(target);
		from_.release_object(stream);
	}
	old.streams_.signals_.clear();
	if (auto &failures = from_.heap_.task_failures) {
		for (const auto &[frame, traces] : failures->traces) {
			auto reader = moved_.find(frame);
			if (reader == moved_.end()) continue;
			for (const auto &[error, text] : traces) {
				auto found = moved_.find(error);
				if (found == moved_.end()) continue;
				auto &target = to_.heap_.task_failures;
				if (!target) target = std::make_unique<TaskFailures>(to_.host_.output);
				target->record(reader->second, found->second, text);
			}
		}
		for (const auto &[frame, saved] : failures->cleanups) {
			auto moved = moved_.find(frame);
			if (moved != moved_.end() && own_field(moved->second, STATUS).i == PENDING) {
				to_.heap_.failure_records(to_.host_.output).cleanups.emplace(moved->second, saved);
			}
		}
		for (const auto &[frame, cause] : failures->causes) {
			auto moved = moved_.find(frame);
			if (moved == moved_.end()) continue;
			auto &target = to_.heap_.task_failures;
			if (!target) target = std::make_unique<TaskFailures>(to_.host_.output);
			target->causes.emplace(moved->second, cause);
		}
		for (auto it = failures->pending.begin(); it != failures->pending.end();) {
			auto moved = moved_.find(it->first);
			if (moved == moved_.end()) { ++it; continue; }
			auto &target = to_.heap_.task_failures;
			if (!target) target = std::make_unique<TaskFailures>(to_.host_.output);
			target->pending.emplace(moved->second, std::move(it->second));
			it = failures->pending.erase(it);
		}
	}
	for (const auto &name : changed_tasks_) {
		to_.host_.output.print("Cancelled a waiting async function after its code changed: " + name);
	}
}

} // namespace vm
} // namespace kas3
