// The same isolated AS3 handler runs on a native thread or in another Wasm instance.
#pragma once

#include "worker_transport.h"

namespace kas3 {
namespace vm {

class WorkerSession {
public:
	WorkerSession(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms);
	~WorkerSession();
	WorkerReply execute(uint32_t p_id, const WorkerBytes &p_value);

private:
	struct State;
	std::unique_ptr<State> state_;
};

} // namespace vm
} // namespace kas3
