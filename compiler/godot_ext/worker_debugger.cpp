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

// Owner statement hooks service parked workers even during a long synchronous frame.
std::atomic<size_t> queued{ 0 };

struct File {
	godot::StringName path;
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
	std::vector<std::pair<uint32_t, uint32_t>> sites_;
	size_t next_site_ = 0;
	std::mutex lock_;
	std::deque<std::shared_ptr<Stop>> waiting_;
	std::condition_variable resumed_;
	std::atomic<bool> pending_{ false };
	std::atomic<bool> enabled_{ false };
	std::chrono::steady_clock::time_point next_refresh_{};

public:
	explicit WorkerGeneration(const ir::Module &p_module) : files_(p_module.files.size()) {
		std::vector<std::vector<uint32_t>> executable(files_.size());
		for (const auto &fn : p_module.functions) {
			if (fn.file >= files_.size() || p_module.files[fn.file].compare(0, 6, "res://") != 0) continue;
			auto &lines = executable[fn.file];
			for (const auto &in : fn.code) {
				if (in.op == ir::Op::Stmt) lines.push_back(ir::source_line(p_module, fn.file, in.position));
			}
		}
		for (size_t i = 0; i < files_.size(); ++i) {
			auto &file = files_[i];
			auto &lines = executable[i];
			if (lines.empty()) continue;
			std::sort(lines.begin(), lines.end());
			lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
			for (auto line : lines) sites_.emplace_back(i, line);
			file.path = godot::String::utf8(p_module.files[i].c_str());
			file.count = static_cast<size_t>(lines.back()) + 1;
			file.active = std::make_unique<std::atomic<bool>[]>(file.count);
			for (size_t line = 0; line < file.count; ++line) file.active[line].store(false, std::memory_order_relaxed);
		}
		refresh(true);
	}

	void attach(vm::Interpreter &p_vm, const std::atomic<bool> &p_shutdown, const uint64_t &p_request) override {
		attach_worker_source_debugger(p_vm, *this, p_shutdown, p_request);
	}

	bool matches(uint32_t p_file, int p_line) const override {
		return enabled_.load(std::memory_order_relaxed) && p_file < files_.size() && p_line >= 0 && static_cast<size_t>(p_line) < files_[p_file].count &&
				files_[p_file].active[p_line].load(std::memory_order_relaxed);
	}

	void refresh(bool p_initial = false) {
		if (sites_.empty()) return;
		const auto now = std::chrono::steady_clock::now();
		if (!p_initial && now < next_refresh_) return;
		auto &engine = *godot::EngineDebugger::get_singleton();
		const bool enabled = source_break_available() && !engine.is_skipping_breakpoints();
		enabled_.store(enabled, std::memory_order_relaxed);
		if (!enabled) {
			next_refresh_ = now + std::chrono::milliseconds(100);
			return;
		}
		// Synchronize launch breakpoints before the first worker starts. Later frames visit a
		// bounded slice because Godot exposes a per-line query, not a breakpoint enumeration.
		const size_t budget = p_initial ? sites_.size() : std::min<size_t>(256, sites_.size());
		for (size_t i = 0; i < budget; ++i) {
			const auto [index, line] = sites_[next_site_++];
			const auto &file = files_[index];
			file.active[line].store(engine.is_breakpoint(line, file.path), std::memory_order_relaxed);
			if (next_site_ == sites_.size()) { next_site_ = 0; break; }
		}
		if (!next_site_) next_refresh_ = now + std::chrono::milliseconds(100);
	}

	std::optional<int> park(Capture p_capture, void *p_session, const std::atomic<bool> &p_shutdown) override {
		auto stop = std::make_shared<Stop>(Stop{ p_capture, p_session, {}, false });
		std::unique_lock<std::mutex> held(lock_);
		waiting_.push_back(stop);
		queued.fetch_add(1, std::memory_order_release);
		pending_.store(true, std::memory_order_release);
		while (!stop->resumed && !p_shutdown.load(std::memory_order_acquire)) {
			resumed_.wait_for(held, std::chrono::milliseconds(10));
		}
		stop->session = nullptr;
		if (stop->resumed) return stop->step;
		auto abandoned = std::find(waiting_.begin(), waiting_.end(), stop);
		if (abandoned != waiting_.end()) {
			waiting_.erase(abandoned);
			queued.fetch_sub(1, std::memory_order_relaxed);
		}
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
			queued.fetch_sub(1, std::memory_order_relaxed);
			pending_.store(!waiting_.empty(), std::memory_order_release);
			// The waiting worker owns this live frame. Copy the visible values before releasing
			// the lock so an interrupt can tear down its VM while the editor still shows them.
			view = stop->capture(stop->session);
		}
		view->borrow = [this, stop](const std::function<void()> &inspect) {
			const std::lock_guard<std::mutex> held(lock_);
			if (!stop->session) return false;
			inspect();
			return true;
		};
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

void poll_worker_debugger(bool p_frame) {
	if (!p_frame && !queued.load(std::memory_order_acquire)) return;
	if (generations.empty() || inspecting || source_break_open()) return;
	inspecting = true;
	// Debugger commands may cause a new program generation to be attached while showing a stop.
	for (size_t i = 0, count = generations.size(); i < count; ++i) {
		if (auto generation = generations[i].lock()) {
			if (p_frame) generation->refresh();
			generation->inspect();
		}
	}
	generations.erase(std::remove_if(generations.begin(), generations.end(), [](const auto &g) { return g.expired(); }), generations.end());
	inspecting = false;
}

} // namespace kas3
#endif
