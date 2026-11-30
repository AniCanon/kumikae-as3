#include "godot_host.h"
#include "work_pool.h"
#include "worker_transport.h"

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#include <algorithm>

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/worker_thread_pool.hpp>

#ifdef __EMSCRIPTEN_PTHREADS__
// Godot's threaded Web template supplies its configured pool size to the engine through this import.
extern "C" int godot_js_os_thread_pool_size_get();
#endif

namespace kas3 {
namespace {

int default_pool_threads() {
#ifdef __EMSCRIPTEN_PTHREADS__
	return godot_js_os_thread_pool_size_get();
#else
	return godot::OS::get_singleton()->get_processor_count();
#endif
}

class GodotWorkPool final : public vm::WorkPool {
	unsigned capacity_ = 0;
	unsigned group_capacity_ = 0;

public:
	GodotWorkPool() {
		if (!godot::OS::get_singleton()->has_feature("threads")) return;
		auto *settings = godot::ProjectSettings::get_singleton();
		const bool editor = godot::Engine::get_singleton()->is_editor_hint();
		const int configured = static_cast<int>(settings->get_setting_with_override("threading/worker_pool/max_threads"));
		const int threads = editor || configured < 0 ? default_pool_threads() : configured;
		if (threads <= 0) return;
		group_capacity_ = std::min(vm::worker_capacity(), static_cast<unsigned>(threads));
		// WorkerThreadPool::init caps low-priority jobs separately from joined, high-priority groups.
		const float ratio = editor ? 0.75f :
				static_cast<float>(settings->get_setting_with_override("threading/worker_pool/low_priority_thread_ratio"));
		const float share = threads * ratio;
		const unsigned background = share < 1.0f ? 1u : static_cast<unsigned>(std::min(static_cast<float>(threads - 1), share));
		capacity_ = std::min(group_capacity_, background);
	}
	unsigned capacity() const override { return capacity_; }
	unsigned group_capacity() const override { return group_capacity_; }
	Ticket submit(Entry p_entry, void *p_data) override {
		return godot::WorkerThreadPool::get_singleton()->add_native_task(p_entry, p_data, false, "ActionScript job");
	}
	bool complete(Ticket p_task) override { return godot::WorkerThreadPool::get_singleton()->is_task_completed(p_task); }
	void join(Ticket p_task) override { godot::WorkerThreadPool::get_singleton()->wait_for_task_completion(p_task); }
	bool group(GroupEntry p_entry, void *p_data, uint32_t p_count) override {
		auto *pool = godot::WorkerThreadPool::get_singleton();
		const auto ticket = pool->add_native_group_task(p_entry, p_data, p_count, p_count, true, "ActionScript parallel loop");
		if (ticket == godot::WorkerThreadPool::INVALID_TASK_ID) return false;
		pool->wait_for_group_task_completion(ticket);
		return true;
	}
};

} // namespace

vm::WorkPool *GodotHost::work_pool() {
	static GodotWorkPool pool;
	return &pool;
}

} // namespace kas3
#else
kas3::vm::WorkPool *kas3::GodotHost::work_pool() { return nullptr; }
#endif
