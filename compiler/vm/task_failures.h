// Failure reports are kept until an await observes the task or its final reference is released.
#pragma once

#include "output.h"
#include "runtime.h"

#include <string>
#include <unordered_map>

namespace kas3 {
namespace vm {

struct TaskFailures {
	Output &output;
	std::unordered_map<Object *, std::string> pending;
	explicit TaskFailures(Output &p_output) : output(p_output) {}
	void released(Object *p_task) {
		auto found = pending.extract(p_task);
		if (found) output.error(found.mapped());
	}
};

} // namespace vm
} // namespace kas3
