// The editor and its mutable breakpoint table run on the game thread. Each worker VM checks a
// read-only view of the source lines and parks only when the debugger wants its actual activation.
#pragma once

#include "worker_code.h"

#include <functional>
#include <optional>

namespace kas3 {

class WorkerStopView {
public:
	virtual ~WorkerStopView() = default;
	// A bounded inspection may borrow the parked worker under its queue lock. Cancellation revokes access.
	std::function<bool(const std::function<void()> &)> borrow;
	// The inspector owns a snapshot. It can finish after cancellation has destroyed the worker VM.
	virtual std::optional<int> show() = 0;
};

class WorkerBreakpoints : public vm::WorkerDebugger {
public:
	using Capture = std::unique_ptr<WorkerStopView> (*)(void *);
	virtual bool matches(uint32_t p_file, int p_line) const = 0;
	virtual std::optional<int> park(Capture p_capture, void *p_session, const std::atomic<bool> &p_shutdown) = 0;
};

void attach_worker_source_debugger(vm::Interpreter &p_vm, WorkerBreakpoints &p_worker, const std::atomic<bool> &p_shutdown, const uint64_t &p_request);

} // namespace kas3
