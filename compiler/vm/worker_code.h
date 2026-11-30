// Same-process jobs and mailboxes can carry an immutable program and a factory for a private native executor.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace kas3::ir { struct Module; }

namespace kas3::vm {
class Interpreter;
struct Host;

class NativeJob {
public:
	virtual ~NativeJob() = default;
	virtual Interpreter &machine() = 0;
};

// Installed only for an interpreted source-debug session. The host can inspect a parked worker
// until its shutdown token changes or the debugger continues the request.
class WorkerDebugger {
public:
	virtual ~WorkerDebugger() = default;
	virtual void attach(Interpreter &, const std::atomic<bool> &p_shutdown, const uint64_t &p_request) = 0;
};

struct WorkerCode {
	using Open = std::unique_ptr<NativeJob> (*)(const void *, const ir::Module &, const Host &, uint32_t, const std::atomic<bool> *);
	const void *program = nullptr;
	Open open = nullptr;
};

// A mailbox may finish an earlier message after its owner switches programs.
struct WorkerImage {
	std::shared_ptr<const ir::Module> module;
	std::shared_ptr<const void> library;
	std::shared_ptr<const std::vector<uint8_t>> packed{}; // Shared across browser ports for one edit.
	std::shared_ptr<WorkerDebugger> debugger{};
	WorkerCode handler{}; // Eligible handler in the pinned library at this FIFO boundary.
};

} // namespace kas3::vm
