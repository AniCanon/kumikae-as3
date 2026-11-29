// Emissions from outside the owner thread wait here with owned arguments. Only an emission or a
// disconnect wakes the owner; idle frames never walk the registrations.
#pragma once

#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/signal.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace kas3 {
namespace vm { class Interpreter; struct Object; }
namespace signal_inbox {

using Arguments = std::vector<godot::Variant>;
// Godot owns the arguments until its listener returns; only a cross-thread emission makes an owned copy.
struct ArgumentView {
	const godot::Variant **borrowed = nullptr;
	const Arguments *owned = nullptr;
	size_t count = 0;
	const godot::Variant &operator[](size_t p_index) const { return owned ? (*owned)[p_index] : *borrowed[p_index]; }
};
struct Source;
struct Wait {
	vm::Interpreter *vm = nullptr; // VM fields are accessed only on its own thread.
	vm::Object *recipient = nullptr;
	godot::Signal signal;
	int32_t capacity = 0;
	bool stream = false;
	uint32_t frame_field = UINT32_MAX;
	uint64_t id = 0;
	std::weak_ptr<Source> source;
	std::mutex mutex;
	bool queued = false;
	bool closed = false;
	bool overflow = false;
	bool fired = false;
	std::unique_ptr<std::deque<Arguments>> pending; // Allocated only on a foreign-thread emission.
};
using Registration = std::shared_ptr<Wait>;
Registration new_registration();

bool watch_source(const Registration &p_wait);
void unwatch_source(const Registration &p_wait);
void disconnected(const Registration &p_wait);
godot::Callable listener(const Registration &p_wait, bool p_connection);
std::vector<std::weak_ptr<Wait>> take_ready();
void deliver(const Registration &p_wait, ArgumentView p_values);
void flush(const Registration &p_wait);

} // namespace signal_inbox
} // namespace kas3
