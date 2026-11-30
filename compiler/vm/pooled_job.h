// Each pooled lane owns one isolated VM. Requests remain in the game thread's map until their result is drained.
#pragma once

#include "work_pool.h"
#include "worker_memory.h"
#include "worker_session.h"

#include <deque>
#include <mutex>
#include <unordered_map>

namespace kas3::vm {

class Jobs;
class PooledJobs {
	struct Lane;
	struct Request {
		Object *task;
		WorkerBytes input;
		WorkerReply reply;
		uint64_t order;
		std::atomic<bool> cancelled{ false };
		Request *next = nullptr; // Links finished results after the worker has stopped using the request.
		Request(Object *p_task, WorkerBytes p_input, uint64_t p_order) : task(p_task), input(std::move(p_input)), order(p_order) {}
	};
	struct Lane {
		PooledJobs &jobs;
		WorkerMemory memory;
		std::unique_ptr<WorkerSession> session;
		std::atomic<bool> stopped{ false };
		std::atomic<bool> active{ false };
		std::mutex mutex; // Protects switching/cancelling the current request and taking unstarted work.
		Request *ready = nullptr;
		Request *current = nullptr;
		WorkPool::Ticket ticket = WorkPool::INVALID; // The game thread submits and reaps.
		explicit Lane(PooledJobs &p_jobs) : jobs(p_jobs) {}
		~Lane();
	};
	Jobs &owner_;
	WorkPool &pool_;
	const ir::Module &module_;
	std::shared_ptr<WorkerDebugger> debugger_;
	uint32_t timeout_;
	std::chrono::milliseconds slice_;
	uint64_t order_ = 0;
	std::deque<Lane> lanes_;
	std::unordered_map<Object *, Request> requests_;
	std::mutex mutex_;
	std::atomic<Request *> submitted_{ nullptr };
	Request *waiting_ = nullptr; // The consumers share this FIFO under mutex_.
	size_t vacant_ = 0; // The game thread reaps and refills host tickets once per drain.
	std::atomic<Request *> completed_{ nullptr };
	bool closing_ = false;
	static void execute(void *p_context);
	static bool select_locked(Lane &p_lane);
	void claim(Lane &p_lane);
	static void publish(std::atomic<Request *> &p_queue, Request *p_request);
	static Request *take(std::atomic<Request *> &p_queue);
	void pump(bool p_reap);

public:
	PooledJobs(Jobs &p_owner, WorkPool &p_pool, const ir::Module &p_module, uint32_t p_timeout, std::shared_ptr<WorkerDebugger> p_debugger);
	~PooledJobs();
	void post(Object *p_task, WorkerBytes p_input);
	void cancel(Object *p_task);
	void cancel_all();
	void drain();
	bool busy() const { return !requests_.empty(); }
	bool contains(Object *p_task) const { return requests_.count(p_task) != 0; }
	size_t running() const;
};

} // namespace kas3::vm
