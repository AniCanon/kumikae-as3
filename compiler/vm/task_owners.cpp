#include "interpreter.h"
#include "task_scheduler.h"

namespace kas3 {
namespace vm {

void Interpreter::cancel_owned_tasks(Object *p_owner) {
	if (tasks_) tasks_->owner_freed(p_owner);
}

void TaskScheduler::own(Object *p_frame, Object *p_owner) {
	if (p_owner && owners_.emplace(p_frame, p_owner).second) {
		owned_[p_owner].insert(p_frame);
		retain(p_frame);
	}
}

void TaskScheduler::forget_owner(Object *p_task) {
	auto owner = owners_.find(p_task);
	if (owner == owners_.end()) return;
	auto frames = owned_.find(owner->second);
	frames->second.erase(p_task);
	if (frames->second.empty()) owned_.erase(frames);
	owners_.erase(owner);
	vm_.release_object(p_task);
}

void TaskScheduler::owner_freed(Object *p_owner) {
	streams_.owner_freed(p_owner);
	auto tasks = owned_.extract(p_owner);
	if (!tasks) return;
	for (Object *frame : tasks.mapped()) {
		owners_.erase(frame);
		cancelled_.insert(frame);
		cancel_now(frame);
		vm_.release_object(frame);
	}
	resume_ready(); // Run pending finally blocks while the owner's Godot children are still alive.
}

} // namespace vm
} // namespace kas3
