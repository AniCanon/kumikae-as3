// When the emitter is freed, its Godot instance binding closes the registrations even if scripts
// retained copies of their callables. Sleeping sources require no polling.
#include "signal_inbox.h"

#include <godot_cpp/core/gdextension_interface_loader.hpp>
#include <godot_cpp/templates/hash_map.hpp>

#include <unordered_map>

namespace kas3::signal_inbox {

struct Emitter;
struct Source {
	Emitter *emitter = nullptr;
	godot::Signal signal;
	std::vector<Registration> waits;
};
struct Emitter {
	uint64_t id;
	godot::HashMap<godot::StringName, Source> signals; // HashMap entries have stable addresses across insertions.
};

namespace {
struct Sources {
	std::mutex mutex;
	std::unordered_map<uint64_t, Emitter *> live;
};
Sources &sources() {
	static Sources all;
	return all;
}
char token;
void *create(void *, void *p_object) {
	auto id = godot::gdextension_interface::object_get_instance_id(p_object);
	auto *source = new Emitter{ id, {} };
	auto &all = sources();
	std::lock_guard<std::mutex> lock(all.mutex);
	all.live.emplace(id, source);
	return source;
}
void destroy(void *, void *, void *p_binding) {
	std::unique_ptr<Emitter> emitter(static_cast<Emitter *>(p_binding));
	auto &all = sources();
	std::lock_guard<std::mutex> lock(all.mutex);
	all.live.erase(emitter->id);
	for (const auto &group : emitter->signals) {
		for (const auto &wait : group.value.waits) {
			wait->source = nullptr;
			disconnected(wait);
		}
	}
}
const GDExtensionInstanceBindingCallbacks callbacks{ &create, &destroy, nullptr };
} // namespace

bool watch_source(const Registration &p_wait, const godot::Signal &p_signal) {
	const uint64_t id = p_signal.get_object_id();
	const auto object = godot::gdextension_interface::object_get_instance_from_id(id);
	if (!object || !godot::gdextension_interface::object_get_instance_binding(object, &token, &callbacks)) return false;
	// Godot can release a binding from another thread. Find it again by its live ObjectID under our
	// lock, without calling into Godot while holding it.
	auto &all = sources();
	std::lock_guard<std::mutex> lock(all.mutex);
	auto it = all.live.find(id);
	if (it == all.live.end()) return false;
	auto &source = it->second->signals[p_signal.get_name()];
	if (!source.emitter) {
		source.emitter = it->second;
		source.signal = p_signal;
	}
	p_wait->source = &source;
	p_wait->source_index = static_cast<uint32_t>(source.waits.size());
	source.waits.push_back(p_wait);
	return true;
}

godot::Signal unwatch_source(const Registration &p_wait) {
	std::lock_guard<std::mutex> lock(sources().mutex);
	auto *source = p_wait->source;
	if (!source) return {};
	if (p_wait->source_index != source->waits.size() - 1) {
		source->waits.back()->source_index = p_wait->source_index;
		source->waits[p_wait->source_index] = std::move(source->waits.back());
	}
	source->waits.pop_back();
	p_wait->source = nullptr;
	auto signal = source->signal;
	if (source->waits.empty()) source->emitter->signals.erase(signal.get_name());
	return signal;
}

} // namespace kas3::signal_inbox
