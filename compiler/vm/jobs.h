// Task.run jobs share a bounded set of isolated executors. Only requests already dispatched own a lane.
#pragma once

#include "runtime.h"
#include "worker_transport.h"

#include <deque>

namespace kas3 {
namespace vm {

class Interpreter;
class Jobs {
	struct Request { Object *task; WorkerBytes bytes; };
	struct Lane { std::unique_ptr<WorkerTransport> transport; Object *task = nullptr; };
	Interpreter &owner_;
	std::deque<Request> pending_;
	std::vector<Lane> lanes_;
	size_t limit_;
	void send();
	void finish(Object *p_task, WorkerReply &p_reply);

public:
	explicit Jobs(Interpreter &p_owner);
	~Jobs();
	void post(Object *p_task, WorkerBytes p_value);
	void drain();
	bool busy() const;
	void cancel_all();
};

} // namespace vm
} // namespace kas3
