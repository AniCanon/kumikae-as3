#include "jobs.h"
#include "parallel_batches.h"

#include "async_protocol.h"
#include "interpreter.h"
#include "worker_values.h"

#include <algorithm>


namespace kas3 {
namespace vm {

Jobs::Jobs(Interpreter &p_owner) : owner_(p_owner) {
	auto *pool = owner_.host_.source.work_pool();
	limit_ = pool ? pool->capacity() : worker_capacity();
	if (pool && limit_) pooled_ = std::make_unique<PooledJobs>(*this, *pool, owner_.worker_module(), owner_.time_limit(), owner_.worker_image_.debugger);
}

Jobs::~Jobs() {
	pooled_.reset();
	for (auto &lane : lanes_) if (lane.transport) lane.transport->interrupt();
	for (auto &lane : lanes_) {
		lane.transport.reset(); // Stop before releasing tasks, callbacks or the shared module.
		if (lane.task) owner_.release_object(lane.task);
	}
	for (auto &request : pending_) owner_.release_object(request.task);
}

bool Jobs::parallel(Object *p_task, Object *p_body, uint32_t p_count) {
	if (!ranges_) ranges_ = std::make_unique<ParallelBatches>(*this, owner_);
	return ranges_->start(p_task, p_body, p_count, limit_);
}

void Jobs::cancel(Object *p_task) {
	submissions_.finish(p_task, owner_.module());
	if (ranges_) ranges_->cancel(p_task);
	if (pooled_) pooled_->cancel(p_task);
}

void Jobs::cancel_all() {
	if (ranges_) ranges_->cancel_all();
	if (pooled_) return pooled_->cancel_all();
	for (const auto &lane : lanes_) {
		if (lane.task) owner_.cancel_task(lane.task);
	}
	for (const auto &request : pending_) owner_.cancel_task(request.task);
}

size_t Jobs::running() const {
	if (pooled_) return pooled_->running();
	return std::count_if(lanes_.begin(), lanes_.end(), [](const Lane &lane) { return lane.task != nullptr; });
}

bool Jobs::contains(Object *p_task) const {
	if (ranges_ && ranges_->contains(p_task)) return true;
	if (pooled_) return pooled_->contains(p_task);
	return std::any_of(lanes_.begin(), lanes_.end(), [&](const Lane &lane) { return lane.task == p_task; }) ||
			std::any_of(pending_.begin(), pending_.end(), [&](const Request &request) { return request.task == p_task; });
}

bool Jobs::busy() const {
	if (pooled_) return pooled_->busy();
	return !pending_.empty() || std::any_of(lanes_.begin(), lanes_.end(), [](const auto &lane) { return lane.task; });
}

void Jobs::post(Object *p_task, WorkerBytes p_value) {
	retain(p_task);
	if (pooled_) return pooled_->post(p_task, std::move(p_value));
	pending_.push_back({ p_task, std::move(p_value) });
	if (limit_) send();
}

void Jobs::send() {
	while (!pending_.empty()) {
		Object *task = pending_.front().task;
		if (!owner_.wants_job_result(task)) {
			owner_.release_object(task);
			pending_.pop_front();
			continue;
		}
		// A Web worker can exit while idle, or just after publishing its last failed request.
		lanes_.erase(std::remove_if(lanes_.begin(), lanes_.end(), [](const auto &lane) {
			return !lane.task && lane.transport->finished();
		}), lanes_.end());
		auto lane = std::find_if(lanes_.begin(), lanes_.end(), [](const auto &each) { return !each.retiring && !each.task; });
		if (lane == lanes_.end()) {
			if (lanes_.size() >= limit_) return;
			auto transport = open_worker_transport(owner_.worker_module(), ir::NONE, owner_.time_limit(), {}, owner_.worker_image_);
			lanes_.push_back({ std::move(transport), nullptr });
			lane = std::prev(lanes_.end());
		}
		if (lane->transport && !lane->transport->shares_atomic_cells() && !pending_.front().bytes.atomics.empty()) {
			pending_.pop_front();
			WorkerReply failure{ 1, {}, WORKER_ATOMIC_ERROR };
			finish(task, failure);
			continue;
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
	if (!ranges_ || !ranges_->finish(p_task, p_reply)) settle(p_task, p_reply, true);
	owner_.release_object(p_task);
}

void Jobs::settle(Object *p_task, WorkerReply &p_reply, bool p_result) {
	if (owner_.wants_job_result(p_task)) {
		Slot value;
		value.bits = 0;
		const auto &field = owner_.module().classes[p_task->klass].fields[ir::async_protocol::RESULT];
		ir::Kind kind = field.kind;
		if (p_result && p_reply.error.empty() && !take_job_result(owner_.heap(), kind, p_reply, value, field.klass, field.engine_type)) {
			p_reply.error = "The job returned a value that does not match its Task.";
		}
		submissions_.finish(p_task, owner_.module(), &p_reply.error);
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
}

void Jobs::drain() {
	if (pooled_) return pooled_->drain();
	if (!limit_) {
		if (pending_.empty()) return;
		Request request = std::move(pending_.front());
		pending_.pop_front();
		if (!owner_.wants_job_result(request.task)) {
			owner_.release_object(request.task);
			return;
		}
		if (!fallback_) fallback_ = std::make_unique<WorkerSession>(owner_.worker_module(), ir::NONE, owner_.time_limit());
		WorkerReply reply = fallback_->execute(1, request.bytes);
		finish(request.task, reply);
		return;
	}
	for (auto &lane : lanes_) {
		if (lane.task && !owner_.wants_job_result(lane.task)) {
			lane.transport->interrupt();
			lane.retiring = true;
			owner_.release_object(lane.task);
			lane.task = nullptr;
		}
		WorkerReply reply;
		if (lane.task && lane.transport->poll(reply)) {
			finish(lane.task, reply);
			lane.task = nullptr;
		}
	}
	lanes_.erase(std::remove_if(lanes_.begin(), lanes_.end(), [](const auto &lane) {
		return lane.retiring && lane.transport->finished();
	}), lanes_.end());
	send();
}

} // namespace vm
} // namespace kas3
