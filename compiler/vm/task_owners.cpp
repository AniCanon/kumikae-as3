#include "async_protocol.h"
#include "interpreter.h"
#include "task_scheduler.h"

namespace kas3::vm {

namespace {
Slot *frame_slot(const ir::Module &p_module, Object *p_frame) {
	const auto &fields = p_module.classes[p_frame->klass].fields;
	if (fields.empty() || fields.back().kind != ir::Kind::I64 || fields.back().name != ir::async_protocol::OWNER_SLOT) return nullptr;
	return &own_field(p_frame, static_cast<uint32_t>(fields.size() - 1));
}

uint64_t location(uint32_t p_owner, size_t p_index) {
	return (uint64_t(p_owner + 1) << 32) | p_index;
}
} // namespace

void Interpreter::cancel_owned_tasks(Object *p_owner) {
	if (tasks_) tasks_->owner_freed(p_owner);
}

uint64_t TaskScheduler::owner_slot(Object *p_frame) const {
	uint64_t slot = 0;
	if (auto *field = frame_slot(vm_.module(), p_frame)) slot = field->bits;
	else if (auto it = legacy_owner_slots_.find(p_frame); it != legacy_owner_slots_.end()) slot = it->second;
	if (!slot) return 0;
	const uint32_t id = static_cast<uint32_t>(slot >> 32) - 1;
	const uint32_t index = static_cast<uint32_t>(slot);
	// Reload may have copied a slot from the old scheduler.
	return id < owners_.size() && index < owners_[id].frames.size() && owners_[id].frames[index] == p_frame ? slot : 0;
}

void TaskScheduler::set_owner_slot(Object *p_frame, uint64_t p_slot) {
	if (auto *field = frame_slot(vm_.module(), p_frame)) field->bits = p_slot;
	else if (p_slot) legacy_owner_slots_[p_frame] = p_slot;
	else legacy_owner_slots_.erase(p_frame);
}

void TaskScheduler::own(Object *p_frame, Object *p_owner) {
	if (!p_owner || owner_slot(p_frame)) return;
	auto [it, fresh] = owner_ids_.try_emplace(p_owner, static_cast<uint32_t>(owners_.size()));
	if (fresh) {
		if (free_owner_ids_.empty()) owners_.emplace_back();
		else {
			it->second = free_owner_ids_.back();
			free_owner_ids_.pop_back();
		}
		owners_[it->second].node = p_owner;
	}
	auto &frames = owners_[it->second].frames;
	set_owner_slot(p_frame, location(it->second, frames.size()));
	frames.push_back(p_frame);
	retain(p_frame);
}

void TaskScheduler::retire_owner(uint32_t p_id) {
	auto &owner = owners_[p_id];
	owner_ids_.erase(owner.node);
	owner.node = nullptr;
	if (owner.frames.capacity() > 64) std::vector<Object *>().swap(owner.frames);
	free_owner_ids_.push_back(p_id);
	if (owner_ids_.empty() && owners_.size() > 256) {
		std::vector<Owner>().swap(owners_);
		std::vector<uint32_t>().swap(free_owner_ids_);
	}
}

void TaskScheduler::forget_owner(Object *p_task) {
	if (owner_ids_.empty()) return;
	const uint64_t slot = owner_slot(p_task);
	if (!slot) return;
	const uint32_t id = static_cast<uint32_t>(slot >> 32) - 1;
	auto &frames = owners_[id].frames;
	const auto index = static_cast<uint32_t>(slot);
	if (index + 1 != frames.size()) {
		frames[index] = frames.back();
		set_owner_slot(frames[index], slot);
	}
	frames.pop_back();
	set_owner_slot(p_task, 0);
	if (frames.empty()) retire_owner(id);
	vm_.release_object(p_task);
}

void TaskScheduler::owner_freed(Object *p_owner) {
	streams_.owner_freed(p_owner);
	auto it = owner_ids_.find(p_owner);
	if (it == owner_ids_.end()) return;
	const uint32_t id = it->second;
	std::vector<Object *> frames;
	frames.swap(owners_[id].frames);
	retire_owner(id);
	// Detach the whole batch before cancellation can settle another task on this owner.
	for (Object *frame : frames) set_owner_slot(frame, 0);
	for (Object *frame : frames) {
		cancelled_.insert(frame);
		cancel_now(frame);
		vm_.release_object(frame);
	}
	resume_ready(); // Run pending finally blocks while the owner's Godot children are still alive.
}

} // namespace kas3::vm
