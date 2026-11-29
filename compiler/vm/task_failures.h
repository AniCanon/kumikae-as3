// Failure reports and per-awaiter stack traces use weak object keys. Two awaiters can catch the same Error.
#pragma once

#include "output.h"
#include "runtime.h"

#include <string>
#include <unordered_map>
#include <unordered_set>

namespace kas3::vm {

struct TaskFailures {
	Output &output;
	std::unordered_map<Object *, std::string> pending;
	std::unordered_map<Object *, std::unordered_map<Object *, std::string>> traces;
	std::unordered_map<Object *, std::unordered_set<Object *>> readers;
	explicit TaskFailures(Output &p_output) : output(p_output) {}
	const std::string *trace(Object *p_task, Object *p_error) const;
	void record(Object *p_task, Object *p_error, std::string p_text);
	void released(Object *p_object);
};

} // namespace kas3::vm
