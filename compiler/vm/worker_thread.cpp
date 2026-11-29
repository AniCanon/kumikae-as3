// A waiting worker consumes no CPU. Shutdown drops queued work and waits only for the current bounded call.
#include "worker_session.h"
#include "thread_handle.h"

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>


namespace kas3 {
namespace vm {
namespace {

struct Request {
	uint32_t id;
	WorkerBytes value;
};

class WorkerThread final : public WorkerTransport {
	std::mutex mutex_;
	std::condition_variable available_;
	std::deque<Request> queued_;
	std::deque<WorkerReply> replies_;
	bool closed_ = false;
	std::atomic<bool> shutdown_{ false };
	bool exited_ = false;
	ThreadHandle thread_;
	const ir::Module &module_;
	uint32_t handler_, timeout_;
	WorkerCode code_;
	static void enter(void *p_self) {
		auto *self = static_cast<WorkerThread *>(p_self);
		self->run(self->module_, self->handler_, self->timeout_);
		std::lock_guard<std::mutex> lock(self->mutex_);
		self->exited_ = true;
	}

	void run(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms) {
		WorkerSession session(p_module, p_handler, p_timeout_ms, &shutdown_, code_);
		for (;;) {
			Request request;
			{
				std::unique_lock<std::mutex> lock(mutex_);
				available_.wait(lock, [&] { return closed_ || !queued_.empty(); });
				if (queued_.empty()) {
					return;
				}
				request = std::move(queued_.front());
				queued_.pop_front();
			}
			WorkerReply reply = session.execute(request.id, request.value);
			std::lock_guard<std::mutex> lock(mutex_);
			if (!shutdown_.load(std::memory_order_relaxed)) replies_.push_back(std::move(reply));
		}
	}

public:
	WorkerThread(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms, WorkerCode p_code) :
			module_(p_module), handler_(p_handler), timeout_(p_timeout_ms), code_(p_code) {}
	bool start() { return thread_.start(enter, this); }
	~WorkerThread() override {
		interrupt();
		thread_.join();
	}
	void interrupt() override {
		{
			std::lock_guard<std::mutex> lock(mutex_);
			closed_ = true;
			shutdown_.store(true, std::memory_order_relaxed);
			queued_.clear();
			replies_.clear();
		}
		available_.notify_one();
	}
	bool post(uint32_t p_id, WorkerBytes p_value) override {
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if (closed_) return false;
			queued_.push_back({ p_id, std::move(p_value) });
		}
		available_.notify_one();
		return true;
	}
	bool poll(WorkerReply &r_reply) override {
		std::lock_guard<std::mutex> lock(mutex_);
		if (replies_.empty()) return false;
		r_reply = std::move(replies_.front());
		replies_.pop_front();
		return true;
	}
	void close() override {
		{
			std::lock_guard<std::mutex> lock(mutex_);
			closed_ = true;
		}
		available_.notify_one();
	}
	bool finished() override {
		std::lock_guard<std::mutex> lock(mutex_);
		return exited_ && replies_.empty();
	}
};

} // namespace

unsigned worker_capacity() { return job_capacity(std::thread::hardware_concurrency()); }

std::unique_ptr<WorkerTransport> open_worker_transport(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms, WorkerCode p_code) {
	auto worker = std::make_unique<WorkerThread>(p_module, p_handler, p_timeout_ms, p_code);
	return worker->start() ? std::move(worker) : nullptr;
}

} // namespace vm
} // namespace kas3
#endif
