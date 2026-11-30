#if !defined(__EMSCRIPTEN__) && (defined(KAS3_MOBILE_SOURCE_DEBUGGER) || (!defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(KAS3_RUNTIME_ONLY)))
#include "source_debugger.h"
#include "source_line.h"
#include "worker_inspector.h"

#include <godot_cpp/classes/engine_debugger.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace kas3 {
namespace {

struct File {
	godot::StringName path;
	std::vector<uint32_t> executable;
	std::unique_ptr<std::atomic<bool>[]> active;
	size_t count = 0;
};

struct Stop {
	WorkerBreakpoints::Capture capture;
	void *session;
	std::optional<int> step;
	bool resumed = false;
};

class WorkerGeneration final : public WorkerBreakpoints {
	std::vector<File> files_;
	std::mutex lock_;
	std::deque<std::shared_ptr<Stop>> waiting_;
	std::condition_variable resumed_;
	std::atomic<bool> pending_{ false };
	std::chrono::steady_clock::time_point next_refresh_{};

public:
	explicit WorkerGeneration(const ir::Module &p_module) : files_(p_module.files.size()) {
		for (const auto &fn : p_module.functions) {
			if (fn.file >= files_.size() || p_module.files[fn.file].compare(0, 6, "res://") != 0) continue;
			auto &file = files_[fn.file];
			for (const auto &in : fn.code) {
				if (in.op == ir::Op::Stmt) file.executable.push_back(ir::source_line(p_module, fn.file, in.position));
			}
		}
		for (size_t i = 0; i < files_.size(); ++i) {
			auto &file = files_[i];
			if (file.executable.empty()) continue;
			std::sort(file.executable.begin(), file.executable.end());
			file.executable.erase(std::unique(file.executable.begin(), file.executable.end()), file.executable.end());
			file.path = godot::String::utf8(p_module.files[i].c_str());
			file.count = static_cast<size_t>(file.executable.back()) + 1;
			file.active = std::make_unique<std::atomic<bool>[]>(file.count);
			for (size_t line = 0; line < file.count; ++line) file.active[line].store(false, std::memory_order_relaxed);
		}
		refresh();
	}

	void attach(vm::Interpreter &p_vm, const std::atomic<bool> &p_shutdown, const uint64_t &p_request) override {
		attach_worker_source_debugger(p_vm, *this, p_shutdown, p_request);
	}

	bool matches(uint32_t p_file, int p_line) const override {
		return p_file < files_.size() && p_line >= 0 && static_cast<size_t>(p_line) < files_[p_file].count &&
				files_[p_file].active[p_line].load(std::memory_order_relaxed);
	}

	void refresh() {
		auto now = std::chrono::steady_clock::now();
		if (now < next_refresh_) return;
		next_refresh_ = now + std::chrono::milliseconds(100);
		auto &engine = *godot::EngineDebugger::get_singleton();
		const bool enabled = source_break_available() && !engine.is_skipping_breakpoints();
		for (const auto &file : files_) {
			for (auto line : file.executable) file.active[line].store(enabled && engine.is_breakpoint(line, file.path), std::memory_order_relaxed);
		}
	}

	std::optional<int> park(Capture p_capture, void *p_session, const std::atomic<bool> &p_shutdown) override {
		auto stop = std::make_shared<Stop>(Stop{ p_capture, p_session, {}, false });
		std::unique_lock<std::mutex> held(lock_);
		waiting_.push_back(stop);
		pending_.store(true, std::memory_order_release);
		while (!stop->resumed && !p_shutdown.load(std::memory_order_acquire)) {
			resumed_.wait_for(held, std::chrono::milliseconds(10));
		}
		if (stop->resumed) return stop->step;
		auto queued = std::find(waiting_.begin(), waiting_.end(), stop);
		if (queued != waiting_.end()) waiting_.erase(queued);
		pending_.store(!waiting_.empty(), std::memory_order_release);
		return {};
	}

	void inspect() {
		if (!pending_.load(std::memory_order_acquire)) return;
		std::shared_ptr<Stop> stop;
		std::unique_ptr<WorkerStopView> view;
		{
			std::lock_guard<std::mutex> held(lock_);
			if (waiting_.empty()) return;
			stop = std::move(waiting_.front());
			waiting_.pop_front();
			pending_.store(!waiting_.empty(), std::memory_order_release);
			// The waiting worker owns this live frame. Copy the visible values before releasing
			// the lock so an interrupt can tear down its VM while the editor still shows them.
			view = stop->capture(stop->session);
		}
		const auto command = view->show(); // No queue lock or VM reference spans an interactive pause.
		std::lock_guard<std::mutex> held(lock_);
		stop->step = command;
		stop->resumed = true;
		resumed_.notify_all();
	}
};

// A committed edit can leave a preceding generation alive for accepted mailbox messages.
std::vector<std::weak_ptr<WorkerGeneration>> generations;
bool inspecting = false;

} // namespace

std::shared_ptr<vm::WorkerDebugger> make_worker_debugger(const ir::Module &p_module) {
	auto generation = std::make_shared<WorkerGeneration>(p_module);
	generations.push_back(generation);
	return generation;
}

void poll_worker_debugger() {
	if (generations.empty() || inspecting || source_break_open()) return;
	inspecting = true;
	// Debugger commands may cause a new program generation to be attached while showing a stop.
	for (size_t i = 0, count = generations.size(); i < count; ++i) {
		if (auto generation = generations[i].lock()) {
			generation->refresh();
			generation->inspect();
		}
	}
	generations.erase(std::remove_if(generations.begin(), generations.end(), [](const auto &g) { return g.expired(); }), generations.end());
	inspecting = false;
}

} // namespace kas3
#endif
