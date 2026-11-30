// Task.run jobs share a bounded set of isolated executors. Only requests already dispatched own a lane.
#pragma once

#include "runtime.h"
#include "pooled_job.h"
#include "worker_submissions.h"

#include <deque>

namespace kas3 {
namespace vm {

class Interpreter;
class ParallelBatches;
class Jobs {
	friend class PooledJobs;
	friend class ParallelBatches;
	std::unique_ptr<ParallelBatches> ranges_;
	struct Request { Object *task; WorkerBytes bytes; };
	struct Lane { std::unique_ptr<WorkerTransport> transport; Object *task = nullptr; bool retiring = false; };
	Interpreter &owner_;
	std::deque<Request> pending_;
	std::vector<Lane> lanes_;
	std::unique_ptr<PooledJobs> pooled_;
	size_t limit_;
	std::unique_ptr<WorkerSession> fallback_;
	WorkerSubmissions<Object *> submissions_;
	void send();
	void finish(Object *p_task, WorkerReply &p_reply);
	void settle(Object *p_task, WorkerReply &p_reply, bool p_result);

public:
	explicit Jobs(Interpreter &p_owner);
	~Jobs();
	bool parallel(Object *p_task, Object *p_body, uint32_t p_count);
	void record_submission(Object *p_task, uint32_t p_function, uint32_t p_position) { submissions_.record(p_task, p_function, p_position); }
	void post(Object *p_task, WorkerBytes p_value);
	void drain();
	bool busy() const;
	size_t running() const;
	bool contains(Object *p_task) const;
	void cancel_all();
	void cancel(Object *p_task);
};

} // namespace vm
} // namespace kas3
