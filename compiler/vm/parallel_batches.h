// Pending groups live on their owner's thread. Internal tasks use the same bounded lanes as Task.run.
#pragma once

#include "parallel_range.h"

#include <unordered_map>

namespace kas3::vm {
class Jobs;
class ParallelBatches {
	struct Batch;
	struct Part { Batch *batch; uint32_t begin, count; };
	Jobs &jobs_;
	Interpreter &vm_;
	std::unordered_map<Object *, std::unique_ptr<Batch>> batches_;
	std::unordered_map<Object *, Part> parts_;
	void end(Object *p_task, bool p_cancel);
public:
	ParallelBatches(Jobs &p_jobs, Interpreter &p_vm);
	~ParallelBatches();
	bool start(Object *p_task, Object *p_body, uint32_t p_count, size_t p_lanes);
	bool finish(Object *p_child, WorkerReply &p_reply);
	bool contains(Object *p_task) const { return batches_.count(p_task) != 0; }
	void cancel(Object *p_task);
	void cancel_all();
};
} // namespace kas3::vm
