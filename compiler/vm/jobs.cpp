#include "jobs.h"

#include "async_protocol.h"
#include "interpreter.h"
#include "worker_values.h"

#include <algorithm>
#include <thread>

namespace kas3 {
namespace vm {

Jobs::Jobs(Interpreter &p_owner) : owner_(p_owner) {
	// Leave room for the game thread. A browser may withhold the hardware count.
	const unsigned cores = std::thread::hardware_concurrency();
	limit_ = cores == 0 ? 2 : std::min(4u, std::max(1u, cores - 1));
}

Jobs::~Jobs() {
	for (auto &lane : lanes_) {
		lane.transport.reset(); // Stop before releasing tasks, callbacks or the shared module.
		if (lane.task) owner_.release_object(lane.task);
	}
	for (auto &request : pending_) owner_.release_object(request.task);
}

void Jobs::cancel_all() {
	for (const auto &lane : lanes_) {
		if (lane.task) owner_.cancel_task(lane.task);
	}
	for (const auto &request : pending_) owner_.cancel_task(request.task);
}

bool Jobs::busy() const {
	return !pending_.empty() || std::any_of(lanes_.begin(), lanes_.end(), [](const auto &lane) { return lane.task; });
}

void Jobs::post(Object *p_task, WorkerBytes p_value) {
	retain(p_task);
	pending_.push_back({ p_task, std::move(p_value) });
	send();
}

void Jobs::send() {
	while (!pending_.empty()) {
		Object *task = pending_.front().task;
		if (!owner_.wants_job_result(task)) {
			owner_.release_object(task);
			pending_.pop_front();
			continue;
		}
		auto lane = std::find_if(lanes_.begin(), lanes_.end(), [](const auto &each) { return !each.task; });
		if (lane == lanes_.end()) {
			if (lanes_.size() >= limit_) return;
			lanes_.push_back({ open_worker_transport(owner_.worker_module(), ir::NONE, owner_.time_limit()), nullptr });
			lane = std::prev(lanes_.end());
		}
		bool accepted = lane->transport && lane->transport->post(1, std::move(pending_.front().bytes));
		pending_.pop_front();
		if (accepted) {
			lane->task = task;
		} else {
			WorkerReply failure{ 1, {}, "Unable to start a worker for Task.run." };
			finish(task, failure);
			lanes_.erase(lane);
		}
	}
}

void Jobs::finish(Object *p_task, WorkerReply &p_reply) {
	if (owner_.wants_job_result(p_task)) {
		Slot value;
		value.bits = 0;
		const auto &field = owner_.module().classes[p_task->klass].fields[ir::async_protocol::RESULT];
		ir::Kind kind = field.kind;
		if (p_reply.error.empty() && !p_reply.value.empty() && !read_worker_value(owner_.heap(), kind, p_reply.value, value, field.klass)) {
			p_reply.error = "The job returned a value that does not match its Task.";
		}
		if (!p_reply.error.empty()) {
			kind = ir::Kind::Any;
			auto first = p_reply.error.substr(0, p_reply.error.find('\n'));
			Object *error = new_error(owner_.heap(), owner_.module().error_class, new_string(first));
			if (error) own_field(error, ir::ERROR_STACK).p = new_string(p_reply.error);
			value = error ? any::object(error) : any::string(new_string(p_reply.error));
		}
		owner_.settle_task(p_task, !p_reply.error.empty(), value);
		owner_.discard(kind, value);
	}
	owner_.release_object(p_task);
}

void Jobs::drain() {
	for (auto &lane : lanes_) {
		WorkerReply reply;
		if (lane.task && lane.transport->poll(reply)) {
			finish(lane.task, reply);
			lane.task = nullptr;
		}
	}
	send();
}

} // namespace vm
} // namespace kas3
