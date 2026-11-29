#pragma once

#include "worker_session.h"
#include "work_pool.h"
#include "worker_memory.h"

namespace kas3::vm {

class PooledJob;

// At most one published result per lane. Only producers push and only the game thread takes a snapshot.
class JobInbox {
	std::atomic<PooledJob *> posted_{ nullptr };
	PooledJob *ready_ = nullptr;

public:
	void post(PooledJob *p_job);
	PooledJob *front();
	void pop();
};

class PooledJob final : public WorkerTransport {
	friend class JobInbox;
	WorkPool &pool_;
	JobInbox &inbox_;
	const ir::Module &module_;
	uint32_t timeout_;
	WorkPool::Ticket ticket_ = WorkPool::INVALID;
	std::atomic<bool> stopped_{ false };
	WorkerMemory memory_;
	std::unique_ptr<WorkerSession> session_;
	uint32_t id_ = 0;
	WorkerBytes input_;
	WorkerReply reply_;
	PooledJob *next_ = nullptr;
	static void execute(void *p_context);

public:
	PooledJob(WorkPool &p_pool, JobInbox &p_inbox, const ir::Module &p_module, uint32_t p_timeout) :
			pool_(p_pool), inbox_(p_inbox), module_(p_module), timeout_(p_timeout) {}
	~PooledJob() override;
	bool post(uint32_t p_id, WorkerBytes p_value) override;
	bool poll(WorkerReply &r_reply) override;
	void interrupt() override { stopped_.store(true, std::memory_order_relaxed); }
	void close() override { interrupt(); }
	bool finished() override { return ticket_ == WorkPool::INVALID; }
};

} // namespace kas3::vm
