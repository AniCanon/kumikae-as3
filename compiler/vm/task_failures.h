// Failure reports and per-awaiter stack traces use weak object keys. Two awaiters can catch the same Error.
#pragma once

#include "output.h"
#include "async_failure.h"
#include "runtime.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace kas3::vm {

struct TaskFailures {
	struct Cleanup { AsyncFailure origin; size_t lines; };
	// A suspending finally can outlive the native/VM stack which caught the exception.
	std::unordered_map<Object *, std::unordered_map<uint32_t, Cleanup>> cleanups;
	std::optional<Cleanup> take_cleanup(Object *p_frame, uint32_t p_register);
	Output &output;
	std::unordered_map<Object *, AsyncFailure> pending;
	// Non-Error values have no Error object on which to look up a stack. Keep their original raw
	// unwind trace with the failed task, even after its first observer has read it.
	std::unordered_map<Object *, AsyncFailure> causes;
	std::unordered_map<Object *, std::unordered_map<Object *, AsyncFailure>> traces;
	std::unordered_map<Object *, std::unordered_set<Object *>> readers;
	explicit TaskFailures(Output &p_output) : output(p_output) {}
	const AsyncFailure *trace(Object *p_task, Object *p_error) const;
	void record(Object *p_task, Object *p_error, AsyncFailure p_report);
	void released(Object *p_object);
};

} // namespace kas3::vm
