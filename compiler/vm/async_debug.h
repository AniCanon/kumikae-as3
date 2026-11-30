// Source-aware async debugging, sampled only when a reader asks for it.
#pragma once

#include "runtime.h"

#include <vector>

namespace kas3::vm {

class Interpreter;
struct AsyncCounts {
	size_t waiting = 0, timers = 0, jobs = 0;
};

// Borrowed from the scheduler, valid while execution is paused.
struct AsyncWait {
	Object *frame;
	std::string description;
};

class AsyncDebug {
	Interpreter &vm_;
	Object *context() const;

public:
	explicit AsyncDebug(Interpreter &p_vm) : vm_(p_vm) {}
	// The resumable source activation held by this frame, borrowed until the VM continues.
	Object *activation_at(size_t p_frame) const;
	// Called while another activation runs. A yielded producer returns to its caller for Step Out.
	bool returned(Object *p_frame, bool p_step_out) const;
	uint32_t line() const;
	std::string site(Object *p_task, uint32_t p_line) const;
	void propagate(Object *p_parent, Object *p_child, Slot p_error);
	Str *stack(Object *p_error) const;
	AsyncCounts counts() const;
	std::vector<AsyncWait> suspended() const;
	std::vector<std::string> waits() const;
};

} // namespace kas3::vm
