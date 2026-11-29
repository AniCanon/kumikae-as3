// Task.run jobs share a bounded set of isolated executors. Only requests already dispatched own a lane.
#pragma once

#include "runtime.h"
#include "pooled_job.h"

#include <deque>

namespace kas3 {
namespace vm {

class Interpreter;
class Jobs {
	friend class PooledJobs;
	struct Request { Object *task; WorkerBytes bytes; };
	struct Lane { std::unique_ptr<WorkerTransport> transport; Object *task = nullptr; bool retiring = false; };
	Interpreter &owner_;
	std::deque<Request> pending_;
	std::vector<Lane> lanes_;
	std::unique_ptr<PooledJobs> pooled_;
	size_t limit_;
	std::unique_ptr<WorkerSession> fallback_;
	void send();
	void finish(Object *p_task, WorkerReply &p_reply);

public:
	explicit Jobs(Interpreter &p_owner);
	~Jobs();
	void post(Object *p_task, WorkerBytes p_value);
	void drain();
	bool busy() const;
	size_t running() const;
	bool contains(Object *p_task) const;
	void cancel_all();
	void cancel(Object *p_task) { if (pooled_) pooled_->cancel(p_task); }
};

} // namespace vm
} // namespace kas3
