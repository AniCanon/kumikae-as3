// One interpreter's suspended functions. Every queued object owns a reference until it leaves the queue.
#pragma once

#include "runtime.h"
#include "task_groups.h"
#include "async_failure.h"
#include "stream_buffers.h"

#include <deque>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace kas3 {
namespace vm {

class Interpreter;

class TaskScheduler {
	friend class Reload;
	friend class StreamBuffers;
	friend class AsyncDebug;
	Interpreter &vm_;
	TaskGroups groups_;
	StreamBuffers streams_;
	uint64_t completed_order_ = 0;
	std::unordered_map<Object *, std::unordered_set<Object *>> children_;
	std::unordered_map<Object *, Object *> parents_; // A local task is owned by exactly one scope until it escapes.
	struct Owner { Object *node = nullptr; std::vector<Object *> frames; };
	std::vector<Owner> owners_;
	std::unordered_map<Object *, uint32_t> owner_ids_;
	std::vector<uint32_t> free_owner_ids_;
	std::unordered_map<Object *, uint64_t> legacy_owner_slots_; // Older modules have no in-frame index.
	uint64_t owner_slot(Object *p_frame) const;
	void set_owner_slot(Object *p_frame, uint64_t p_slot);
	void retire_owner(uint32_t p_id);
	struct Waiters { Object *first = nullptr; Object *last = nullptr; };
	struct Wait {
		Object *child;
		Object *previous;
		Object *next;
		uint32_t line;
		bool scoped;
	};
	std::unordered_map<Object *, Waiters> waiters_;
	std::unordered_map<Object *, Wait> waiting_;
	std::multimap<double, Object *> timers_;
	std::unordered_map<Object *, decltype(timers_)::iterator> alarms_;
	std::deque<Object *> ready_;
	std::unordered_set<Object *> signals_;
	struct FrameSignal { Object *frame; uint32_t field; uint32_t line; };
	std::vector<FrameSignal> frame_signals_; // The frame holds its one-based index until emission or cancellation.
	bool has_frame_signal(Object *p_frame) const;
	void add_frame_signal(Object *p_frame, uint32_t p_field, uint32_t p_line);
	FrameSignal remove_frame_signal(Object *p_frame);
	std::deque<Object *> cancellations_;
	std::unordered_set<Object *> cancelled_;
	bool draining_ = false;
	double time_ = 0;

	void remove_timer(Object *p_task);
	void detach_wait(Object *p_parent, const Wait &p_wait);
	bool mark_cancelled(Object *p_task);
	void cancel_now(Object *p_task);
	void forget_owner(Object *p_task);
	void resume_ready();

public:
	explicit TaskScheduler(Interpreter &p_vm) : vm_(p_vm), groups_(p_vm, *this), streams_(p_vm, *this) {}
	~TaskScheduler();
	bool wait(Object *p_parent, Object *p_child, uint32_t p_line = 0, bool p_scoped = false);
	uint64_t order(Object *p_task) const;
	void settle(Object *p_task, bool p_failed, Slot p_value);
	void observed(Object *p_task);
	void inherit_failure(Object *p_target, Object *p_child, Slot p_error);
	AsyncFailure caught_failure; // Filled by the async frame catch immediately before TaskFail.
	void remember_failure(Object *p_task, Slot p_value);
	void delay(Object *p_task, double p_seconds);
	void own(Object *p_frame, Object *p_owner);
	void owner_freed(Object *p_owner);
	void child(Object *p_scope, Object *p_task);
	void escape(Object *p_task);
	void end_scope(Object *p_scope);
	void signal(Object *p_task);
	bool start_frame_signal(Object *p_frame, void *p_signal, uint32_t p_field);
	void deliver_frame_signal(Object *p_frame, bool p_failed, Slot p_value);
	StreamBuffers &streams() { return streams_; }
	TaskGroups &groups() { return groups_; }
	void cancel(Object *p_task);
	bool cancellation_requested(Object *p_task) const { return cancelled_.count(p_task) != 0; }
	bool take_cancellation(Object *p_task);
	void drain(double p_seconds);
	void resume();
	bool has_timers() const { return !timers_.empty(); }
	double next_delay() const;
};

} // namespace vm
} // namespace kas3
