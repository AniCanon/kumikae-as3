#include "pooled_job.h"

namespace kas3::vm {

void JobInbox::post(PooledJob *p_job) {
	auto *head = posted_.load(std::memory_order_relaxed);
	do {
		p_job->next_ = head;
	} while (!posted_.compare_exchange_weak(head, p_job, std::memory_order_release, std::memory_order_relaxed));
}

PooledJob *JobInbox::front() {
	if (!ready_) {
		auto *job = posted_.exchange(nullptr, std::memory_order_acquire);
		while (job) {
			auto *next = job->next_;
			job->next_ = ready_;
			ready_ = job;
			job = next;
		}
	}
	return ready_;
}

void JobInbox::pop() {
	ready_ = ready_->next_;
}

void PooledJob::execute(void *p_context) {
	auto &job = *static_cast<PooledJob *>(p_context);
	WorkerMemory::Scope scope(job.memory_);
	if (!job.stopped_.load(std::memory_order_relaxed)) {
		if (!job.session_) job.session_ = std::make_unique<WorkerSession>(job.module_, ir::NONE, job.timeout_, &job.stopped_);
		job.reply_ = job.session_->execute(job.id_, job.input_);
	}
	job.input_ = {};
	job.inbox_.post(&job);
}

bool PooledJob::post(uint32_t p_id, WorkerBytes p_value) {
	if (ticket_ != WorkPool::INVALID || stopped_.load(std::memory_order_relaxed)) return false;
	id_ = p_id;
	input_ = std::move(p_value);
	ticket_ = pool_.submit(execute, this);
	return ticket_ != WorkPool::INVALID;
}

bool PooledJob::poll(WorkerReply &r_reply) {
	if (ticket_ == WorkPool::INVALID || !pool_.complete(ticket_)) return false;
	pool_.join(ticket_); // The completion check makes this a reap, with no wait on the calling frame.
	ticket_ = WorkPool::INVALID;
	r_reply = std::move(reply_);
	return true;
}

PooledJob::~PooledJob() {
	interrupt();
	if (ticket_ != WorkPool::INVALID) pool_.join(ticket_);
	WorkerMemory::Scope scope(memory_);
	session_.reset();
}

} // namespace kas3::vm
