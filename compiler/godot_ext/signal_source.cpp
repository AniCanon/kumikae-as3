// The emitter may be freed while someone still holds a copy of its listener. Observe the Godot object
// itself so this still ends every wait, without scanning sleeping signals in the language frame.
#include "signal_inbox.h"

#include <godot_cpp/core/gdextension_interface_loader.hpp>

#include <unordered_map>

namespace kas3::signal_inbox {

struct Source {
	std::mutex mutex;
	std::unordered_map<uint64_t, std::weak_ptr<Wait>> registrations;
};

namespace {
char token;
void *create(void *, void *) { return new std::shared_ptr<Source>(std::make_shared<Source>()); }
void destroy(void *, void *, void *p_binding) {
	std::unique_ptr<std::shared_ptr<Source>> binding(static_cast<std::shared_ptr<Source> *>(p_binding));
	std::lock_guard<std::mutex> held((*binding)->mutex);
	for (const auto &entry : (*binding)->registrations) {
		if (auto wait = entry.second.lock()) disconnected(wait);
	}
}
const GDExtensionInstanceBindingCallbacks callbacks{ &create, &destroy, nullptr };
} // namespace

bool watch_source(const Registration &p_wait) {
	const auto source = godot::gdextension_interface::object_get_instance_from_id(p_wait->signal.get_object_id());
	if (!source) return false;
	auto *binding = static_cast<std::shared_ptr<Source> *>(
			godot::gdextension_interface::object_get_instance_binding(source, &token, &callbacks));
	if (!binding) return false;
	std::lock_guard<std::mutex> held((*binding)->mutex);
	(*binding)->registrations.emplace(p_wait->id, p_wait);
	p_wait->source = *binding;
	return true;
}

void unwatch_source(const Registration &p_wait) {
	if (auto source = p_wait->source.lock()) {
		std::lock_guard<std::mutex> held(source->mutex);
		source->registrations.erase(p_wait->id);
	}
}

} // namespace kas3::signal_inbox
