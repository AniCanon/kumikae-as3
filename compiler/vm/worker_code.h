// Same-process jobs and mailboxes can carry an immutable program and a factory for a private native executor.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

namespace kas3::ir { struct Module; }

namespace kas3::vm {
class Interpreter;
struct Host;

class NativeJob {
public:
	virtual ~NativeJob() = default;
	virtual Interpreter &machine() = 0;
};

struct WorkerCode {
	using Open = std::unique_ptr<NativeJob> (*)(const void *, const ir::Module &, const Host &, uint32_t, const std::atomic<bool> *);
	const void *program = nullptr;
	Open open = nullptr;
};

} // namespace kas3::vm
