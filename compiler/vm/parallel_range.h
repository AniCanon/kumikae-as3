// Compact, independently owned numeric ranges for an asynchronous indexed loop.
#pragma once

#include "parallel_capture.h"
#include "worker_transport.h"

#include <unordered_set>

namespace kas3::vm {

class Interpreter;

class ParallelSnapshot {
	struct View {
		Vector *owner;
		uint32_t length;
		size_t width;
		std::vector<uint8_t> original, updated;
	};
	Heap &heap_;
	std::vector<View> views_;
	WorkerBytes bindings_;
	void bind(const ParallelCapture &p_capture, uint32_t p_count, const std::unordered_set<uint32_t> &p_fields);
public:
	ParallelSnapshot(Heap &p_heap, const ParallelCapture &p_capture, uint32_t p_count, const ir::Function &p_body);
	~ParallelSnapshot();
	WorkerBytes packet(uint32_t p_function, uint32_t p_begin, uint32_t p_count) const;
	bool accept(const WorkerBytes &p_data, uint32_t p_begin, uint32_t p_count);
	bool commit();
};

bool is_parallel_packet(const WorkerBytes &p_bytes);
WorkerReply execute_parallel_range(Interpreter &p_vm, uint32_t p_id, const WorkerBytes &p_bytes,
		const std::atomic<bool> *p_stop, std::string &p_error);

} // namespace kas3::vm
