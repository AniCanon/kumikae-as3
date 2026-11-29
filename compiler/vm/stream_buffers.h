// Subscriptions exist only for actively consumed streams. The AS3 object owns its queue and input snapshot.
#pragma once

#include "runtime.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kas3::vm {

class Interpreter;
class TaskScheduler;

class StreamBuffers {
	friend class Reload;
	Interpreter &vm_;
	TaskScheduler &scheduler_;
	std::unordered_map<Object *, std::vector<Object *>> interests_; // One strong stream reference per occurrence.
	std::unordered_set<Object *> signals_; // One reference per connected stream.
	std::unordered_map<Object *, std::unordered_set<Object *>> owned_;
	std::unordered_map<Object *, Object *> owners_;
	bool enqueue(Object *p_stream, Slot p_value);
	bool dequeue(Object *p_stream);
	void release_inputs(Object *p_stream, bool p_cancel);
	void answer(Object *p_stream, bool p_value);
	void receive(Object *p_stream, Object *p_child);
	void begin(Object *p_stream);
	void publish(Object *p_stream, Slot p_typed);
	void disconnect(Object *p_stream);

public:
	StreamBuffers(Interpreter &p_vm, TaskScheduler &p_scheduler) : vm_(p_vm), scheduler_(p_scheduler) {}
	~StreamBuffers();
	bool waiting_signal(Object *p_task) const;
	bool connected(Object *p_stream) const { return signals_.count(p_stream) != 0; }
	bool results(Object *p_stream, Vector *p_tasks);
	void notify(Object *p_child);
	void pull(Object *p_stream, Object *p_task);
	void close(Object *p_stream);
	void emit(Object *p_stream, Slot p_any);
	void end(Object *p_stream);
	void fail(Object *p_stream, Slot p_error, bool p_discard);
	void own(Object *p_stream, Object *p_owner);
	void disown(Object *p_stream);
	void owner_freed(Object *p_owner);
};

} // namespace kas3::vm
