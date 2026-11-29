#include "async_monitors.h"

#include "program.h"
#include <godot_cpp/classes/performance.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace kas3 {

namespace {
int64_t waiting() { return static_cast<int64_t>(Project::async_counts().waiting); }
int64_t timers() { return static_cast<int64_t>(Project::async_counts().timers); }
int64_t jobs() { return static_cast<int64_t>(Project::async_counts().jobs); }
} // namespace

void async_monitors(bool p_install) {
	auto *performance = godot::Performance::get_singleton();
	if (!performance) return;
	const auto set = [&](const char *name, const godot::Callable &callback) {
		if (p_install) performance->add_custom_monitor(name, callback);
		else if (performance->has_custom_monitor(name)) performance->remove_custom_monitor(name);
	};
	set("Kumikae/Waiting Tasks", callable_mp_static(&waiting));
	set("Kumikae/Timers", callable_mp_static(&timers));
	set("Kumikae/Running Jobs", callable_mp_static(&jobs));
}

} // namespace kas3
