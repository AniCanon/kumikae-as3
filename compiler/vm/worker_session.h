// The same isolated AS3 handler runs on a native thread or in another Wasm instance.
#pragma once

#include "worker_transport.h"

#include <atomic>

namespace kas3 {
namespace vm {

class WorkerSession {
public:
	WorkerSession(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms, const std::atomic<bool> *p_shutdown = nullptr, WorkerCode p_code = {}, WorkerImage p_image = {});
	~WorkerSession();
	void reload(WorkerImage p_image, uint32_t p_handler);
	WorkerReply execute(uint32_t p_id, const WorkerBytes &p_value);

private:
	struct State;
	std::unique_ptr<State> state_;
	std::string reload_error_;
};

} // namespace vm
} // namespace kas3
