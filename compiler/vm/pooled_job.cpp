#include "pooled_job.h"

#include "interpreter.h"
#include "jobs.h"

#include <algorithm>
#include <chrono>

namespace kas3::vm {

PooledJobs::PooledJobs(Jobs &p_owner, WorkPool &p_pool, const ir::Module &p_module, uint32_t p_timeout, std::shared_ptr<WorkerDebugger> p_debugger) :
		owner_(p_owner), pool_(p_pool), module_(p_module), debugger_(std::move(p_debugger)), timeout_(p_timeout), slice_(p_pool.slice()) {
	for (unsigned i = 0; i < pool_.capacity(); ++i) lanes_.emplace_back(*this);
	vacant_ = lanes_.size();
}

PooledJobs::Lane::~Lane() {
	WorkerMemory::Scope scope(memory);
	session.reset();
}

PooledJobs::~PooledJobs() {
	{
		std::lock_guard<std::mutex> lock(mutex_);
		closing_ = true;
		for (auto &entry : requests_) entry.second.cancelled.store(true, std::memory_order_relaxed);
		for (auto &lane : lanes_) {
			std::lock_guard<std::mutex> lane_lock(lane.mutex);
			lane.stopped.store(true, std::memory_order_relaxed);
		}
	}
	for (auto &lane : lanes_) if (lane.ticket != WorkPool::INVALID) pool_.join(lane.ticket);
	for (auto &[task, request] : requests_) owner_.owner_.release_object(task);
}

void PooledJobs::publish(std::atomic<Request *> &p_queue, Request *p_request) {
	auto *head = p_queue.load(std::memory_order_relaxed);
	do {
		p_request->next = head;
	} while (!p_queue.compare_exchange_weak(head, p_request, std::memory_order_release, std::memory_order_relaxed));
}

bool PooledJobs::select_locked(Lane &p_lane) {
	if (!p_lane.ready) return false;
	auto *request = p_lane.ready;
	p_lane.ready = request->next;
	p_lane.current = request;
	p_lane.stopped.store(request->cancelled.load(std::memory_order_relaxed), std::memory_order_relaxed);
	p_lane.active.store(true, std::memory_order_relaxed);
	return true;
}

void PooledJobs::claim(Lane &p_lane) {
	std::lock_guard<std::mutex> lock(mutex_);
	if (closing_) return;
	if (!waiting_) waiting_ = take(submitted_);
	if (!waiting_) {
		// An expensive job at the front of a lane must not strand work behind it.
		for (auto &other : lanes_) {
			if (&other == &p_lane) continue;
			std::lock_guard<std::mutex> other_lock(other.mutex);
			if ((waiting_ = std::exchange(other.ready, nullptr))) break;
		}
	}
	if (!waiting_) return;
	constexpr size_t BATCH_SIZE = 8;
	auto *head = waiting_;
	auto *tail = head;
	for (size_t n = 1; n < BATCH_SIZE && tail->next; ++n) tail = tail->next;
	waiting_ = std::exchange(tail->next, nullptr);
	std::lock_guard<std::mutex> lane_lock(p_lane.mutex);
	p_lane.ready = head;
	select_locked(p_lane);
}

void PooledJobs::execute(void *p_context) {
	auto &lane = *static_cast<Lane *>(p_context);
	auto &jobs = lane.jobs;
	WorkerMemory::Scope scope(lane.memory);
	const auto began = std::chrono::steady_clock::now();
	while (auto *request = lane.current) {
		if (!lane.stopped.load(std::memory_order_relaxed)) {
			if (!lane.session) {
				WorkerImage image;
				image.debugger = jobs.debugger_;
				lane.session = std::make_unique<WorkerSession>(jobs.module_, ir::NONE, jobs.timeout_, &lane.stopped, WorkerCode{}, std::move(image));
			}
			request->reply = lane.session->execute(1, request->input);
		}
		request->input = {};
		{
			std::lock_guard<std::mutex> lock(lane.mutex);
			lane.current = nullptr;
			publish(jobs.completed_, request); // Release to the owner before claiming the next result.
			if (std::chrono::steady_clock::now() - began >= jobs.slice_) break;
			if (select_locked(lane)) continue;
		}
		jobs.claim(lane);
	}
	lane.active.store(false, std::memory_order_release);
}

void PooledJobs::pump(bool p_reap) {
	for (auto &lane : lanes_) {
		if (lane.active.load(std::memory_order_acquire)) continue;
		if (lane.ticket != WorkPool::INVALID) {
			if (!p_reap || !pool_.complete(lane.ticket)) continue;
			pool_.join(lane.ticket); // Already finished. Ordinary drains never join an executing callback.
			lane.ticket = WorkPool::INVALID;
			++vacant_;
		}
		{
			std::lock_guard<std::mutex> lock(lane.mutex);
			select_locked(lane);
		}
		if (!lane.current) claim(lane);
		if (!lane.current) continue;
		lane.ticket = pool_.submit(execute, &lane);
		if (lane.ticket == WorkPool::INVALID) {
			auto *request = std::exchange(lane.current, nullptr);
			request->reply.error = "Unable to start a worker for Task.run.";
			publish(completed_, request);
			lane.active.store(false, std::memory_order_relaxed);
		} else {
			--vacant_;
		}
	}
}

void PooledJobs::post(Object *p_task, WorkerBytes p_input) {
	auto [at, inserted] = requests_.try_emplace(p_task, p_task, std::move(p_input), ++order_);
	if (!inserted) {
		owner_.owner_.release_object(p_task);
		return;
	}
	publish(submitted_, &at->second);
	if (vacant_) pump(false);
}

void PooledJobs::cancel(Object *p_task) {
	auto at = requests_.find(p_task);
	if (at == requests_.end()) return;
	auto &request = at->second;
	request.cancelled.store(true, std::memory_order_relaxed);
	for (auto &lane : lanes_) {
		std::lock_guard<std::mutex> lock(lane.mutex);
		if (lane.current == &request) lane.stopped.store(true, std::memory_order_relaxed);
	}
}

void PooledJobs::cancel_all() {
	std::vector<std::pair<uint64_t, Object *>> ordered;
	for (const auto &[task, request] : requests_) ordered.emplace_back(request.order, task);
	std::sort(ordered.begin(), ordered.end());
	for (const auto &item : ordered) owner_.owner_.cancel_task(item.second);
}

size_t PooledJobs::running() const {
	return std::count_if(lanes_.begin(), lanes_.end(), [](const Lane &lane) { return lane.active.load(std::memory_order_relaxed); });
}

PooledJobs::Request *PooledJobs::take(std::atomic<Request *> &p_queue) {
	auto *head = p_queue.exchange(nullptr, std::memory_order_acquire);
	Request *ordered = nullptr;
	while (head) {
		auto *next = head->next;
		head->next = ordered;
		ordered = head;
		head = next;
	}
	return ordered;
}

void PooledJobs::drain() {
	auto *ordered = take(completed_);
	while (ordered) {
		auto *request = ordered;
		ordered = request->next;
		Object *task = request->task;
		owner_.finish(task, request->reply);
		requests_.erase(task);
	}
	pump(true);
}

} // namespace kas3::vm
