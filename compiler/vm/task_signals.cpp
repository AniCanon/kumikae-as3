#include "task_scheduler.h"

#include "async_debug.h"
#include "async_protocol.h"
#include "interpreter.h"

namespace kas3::vm {
using ir::async_protocol::SIGNAL_INDEX;

bool TaskScheduler::has_frame_signal(Object *p_frame) const {
	const auto &fields = vm_.module().classes[p_frame->klass].fields;
	if (fields.size() <= SIGNAL_INDEX || fields[SIGNAL_INDEX].name != "$signalIndex") return false;
	const uint32_t index = own_field(p_frame, SIGNAL_INDEX).u;
	return index && index <= frame_signals_.size() && frame_signals_[index - 1].frame == p_frame;
}

void TaskScheduler::add_frame_signal(Object *p_frame, uint32_t p_field, uint32_t p_line) {
	retain(p_frame);
	vm_.heap().collector.park_root(p_frame);
	frame_signals_.push_back({ p_frame, p_field, p_line });
	own_field(p_frame, SIGNAL_INDEX).u = static_cast<uint32_t>(frame_signals_.size());
}

TaskScheduler::FrameSignal TaskScheduler::remove_frame_signal(Object *p_frame) {
	const uint32_t index = own_field(p_frame, SIGNAL_INDEX).u;
	auto &slot = frame_signals_[index - 1];
	const FrameSignal removed = slot;
	vm_.heap().collector.unpark_root(p_frame);
	slot = frame_signals_.back();
	own_field(slot.frame, SIGNAL_INDEX).u = index;
	frame_signals_.pop_back();
	own_field(p_frame, SIGNAL_INDEX).u = 0;
	return removed;
}

bool TaskScheduler::start_frame_signal(Object *p_frame, void *p_signal, uint32_t p_field) {
	if (has_frame_signal(p_frame) || !vm_.host_.source.await_frame_signal(vm_, p_frame, p_signal, p_field)) return false;
	add_frame_signal(p_frame, p_field, AsyncDebug(vm_).line());
	return true;
}

void TaskScheduler::deliver_frame_signal(Object *p_frame, bool p_failed, Slot p_value) {
	if (!has_frame_signal(p_frame)) return;
	const auto wait = remove_frame_signal(p_frame);
	const auto &fields = vm_.module().classes[p_frame->klass].fields;
	const uint32_t field = p_failed ? ir::async_protocol::ERROR : wait.field;
	vm_.set_field(p_frame, field, vm_.heap().share(fields[field].kind, p_value));
	ready_.push_back(p_frame);
}

void Interpreter::deliver_frame_signal(Object *p_frame, bool p_failed, Slot p_value) {
	if (tasks_) tasks_->deliver_frame_signal(p_frame, p_failed, p_value);
}

} // namespace kas3::vm
