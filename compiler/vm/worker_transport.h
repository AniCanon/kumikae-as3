// One FIFO endpoint owned by the calling interpreter. Both sides own their bytes.
#pragma once

#include "ir_module.h"

#include <memory>

namespace kas3 {
namespace vm {

using WorkerBytes = std::vector<uint8_t>;

struct WorkerReply {
	uint32_t id = 0;
	WorkerBytes value;
	std::string error;
};

class WorkerTransport {
public:
	virtual ~WorkerTransport() = default;
	virtual bool post(uint32_t p_id, WorkerBytes p_value) = 0;
	virtual bool poll(WorkerReply &r_reply) = 0;
	virtual void close() = 0; // Finish all accepted messages, then stop.
	virtual bool finished() = 0; // Its thread has finished and every reply has been taken.
};

std::unique_ptr<WorkerTransport> open_worker_transport(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms);

} // namespace vm
} // namespace kas3
