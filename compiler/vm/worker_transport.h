// One FIFO endpoint owned by the calling interpreter. Both sides own their bytes.
#pragma once

#include "ir_module.h"
#include "atomic_cell.h"
#include "worker_graph.h"
#include "worker_code.h"
#include "job_vector.h"

#include <memory>

namespace kas3 {
namespace vm {

struct WorkerBytes : std::vector<uint8_t> {
	using std::vector<uint8_t>::vector;
	WorkerBytes() = default;
	WorkerBytes(std::vector<uint8_t> p_bytes) : std::vector<uint8_t>(std::move(p_bytes)) {}
	// Same-memory jobs can carry zero or one unboxed scalar without allocating a byte buffer.
	struct Scalar { uint32_t job = ir::NONE; ir::Kind kind = ir::Kind::Void; Slot value{}; } scalar;
	enum class Result { Copy, Containers, Plain };
	Result result = Result::Copy;
	std::vector<std::shared_ptr<void>> resources; // Native, exclusively owned Godot results.
	WorkerCode code; // A borrowed program is valid until the owner has interrupted and joined its jobs.
	std::unique_ptr<std::vector<JobVector>> inputs; // Single-use numeric storage, only on same-memory job transports.
	std::vector<AtomicCell> atomics; // Packet-local indices refer to the shared backing of each typed AtomicInt.
};

inline constexpr const char *WORKER_ATOMIC_ERROR = "AtomicInt requires shared memory between worker contexts on this host.";

struct WorkerReply {
	uint32_t id = 0;
	WorkerBytes value;
	std::string error;
	std::unique_ptr<WorkerGraph> owned = nullptr;
};

class WorkerTransport {
public:
	virtual ~WorkerTransport() = default;
	virtual bool shares_atomic_cells() const { return true; }
	virtual bool post(uint32_t p_id, WorkerBytes p_value) = 0;
	virtual bool poll(WorkerReply &r_reply) = 0;
	virtual void reload(WorkerImage p_image, uint32_t p_handler) = 0; // FIFO boundary between generations.
	virtual void interrupt() = 0; // Drop queued work and interrupt the current job without waiting on its caller.
	virtual void close() = 0; // Finish all accepted messages, then stop.
	virtual bool finished() = 0; // Its thread has finished and every reply has been taken.
};

inline unsigned job_capacity(unsigned p_cores) {
	return p_cores == 0 ? 2 : p_cores <= 2 ? 1 : p_cores > 4 ? 4 : p_cores - 1;
}
unsigned worker_capacity();

std::unique_ptr<WorkerTransport> open_worker_transport(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms, WorkerCode p_code = {}, WorkerImage p_image = {});

} // namespace vm
} // namespace kas3
