// Source-aware async debugging, sampled only when a reader asks for it.
#pragma once

#include "runtime.h"

#include <vector>

namespace kas3::vm {

class Interpreter;
struct AsyncCounts {
	size_t waiting = 0, timers = 0, jobs = 0;
};

class AsyncDebug {
	Interpreter &vm_;
	Object *context() const;

public:
	explicit AsyncDebug(Interpreter &p_vm) : vm_(p_vm) {}
	uint32_t line() const;
	std::string site(Object *p_task, uint32_t p_line) const;
	void propagate(Object *p_parent, Object *p_child, Slot p_error);
	Str *stack(Object *p_error) const;
	AsyncCounts counts() const;
	std::vector<std::string> waits() const;
};

} // namespace kas3::vm
