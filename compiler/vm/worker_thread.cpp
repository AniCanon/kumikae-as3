// A waiting worker consumes no CPU. Shutdown drops queued work and waits only for the current bounded call.
#include "worker_session.h"
#include "thread_handle.h"

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <variant>


namespace kas3 {
namespace vm {
namespace {

struct Request {
	uint32_t id;
	std::variant<WorkerBytes, WorkerImage> value;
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
	WorkerImage initial_;
	static void enter(void *p_self) {
		auto *self = static_cast<WorkerThread *>(p_self);
		self->run(self->module_, self->handler_, self->timeout_);
		std::lock_guard<std::mutex> lock(self->mutex_);
		self->exited_ = true;
	}

	void run(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms) {
		WorkerSession session(p_module, p_handler, p_timeout_ms, &shutdown_, code_, std::move(initial_));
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
			if (auto *image = std::get_if<WorkerImage>(&request.value)) {
				session.reload(std::move(*image), request.id);
				continue;
			}
			WorkerReply reply = session.execute(request.id, std::get<WorkerBytes>(request.value));
			std::lock_guard<std::mutex> lock(mutex_);
			if (!shutdown_.load(std::memory_order_relaxed)) replies_.push_back(std::move(reply));
		}
	}

public:
	WorkerThread(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms, WorkerCode p_code, WorkerImage p_image) :
			module_(p_module), handler_(p_handler), timeout_(p_timeout_ms), code_(p_code), initial_(std::move(p_image)) {}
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
	void reload(WorkerImage p_image, uint32_t p_handler) override {
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if (closed_) return;
			queued_.push_back({ p_handler, std::move(p_image) });
		}
		available_.notify_one();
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

std::unique_ptr<WorkerTransport> open_worker_transport(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms, WorkerCode p_code, WorkerImage p_image) {
	auto worker = std::make_unique<WorkerThread>(p_module, p_handler, p_timeout_ms, p_code, std::move(p_image));
	return worker->start() ? std::move(worker) : nullptr;
}

} // namespace vm
} // namespace kas3
#endif
