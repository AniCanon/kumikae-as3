#include "godot_host.h"
#include "work_pool.h"
#include "worker_transport.h"

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#include <algorithm>

#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/worker_thread_pool.hpp>

namespace kas3 {
namespace {

class GodotWorkPool final : public vm::WorkPool {
	unsigned capacity_ = 0;

public:
	GodotWorkPool() {
		if (!godot::OS::get_singleton()->has_feature("threads")) return;
		const auto configured = static_cast<int64_t>(godot::ProjectSettings::get_singleton()->get_setting_with_override("threading/worker_pool/max_threads"));
		capacity_ = vm::worker_capacity();
		if (configured >= 0) capacity_ = static_cast<unsigned>(std::min<int64_t>(capacity_, configured));
	}
	unsigned capacity() const override { return capacity_; }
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
