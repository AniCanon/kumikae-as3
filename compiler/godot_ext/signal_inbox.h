// Emissions from outside the owner thread wait here with owned arguments. Only an emission or a
// disconnect wakes the owner; idle frames never walk the registrations.
#pragma once

#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/signal.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <atomic>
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
	const godot::Variant *const *borrowed = nullptr;
	const Arguments *owned = nullptr;
	size_t count = 0;
	const godot::Variant &operator[](size_t p_index) const { return owned ? (*owned)[p_index] : *borrowed[p_index]; }
};
struct Source;
class Blocks;
struct Wait {
	vm::Interpreter *vm = nullptr; // VM fields are accessed only on its own thread.
	vm::Object *recipient = nullptr;
	Source *source = nullptr; // Access only under the source registry lock.
	Blocks *pool = nullptr;
	std::unique_ptr<std::deque<Arguments>> pending; // Only a foreign-thread emission allocates this.
	std::atomic<uint32_t> references{ 1 };
	uint32_t source_index = 0;
	uint32_t frame_field = UINT32_MAX;
	int32_t capacity = 0;
	std::atomic<bool> closed{ false };
	bool stream = false;
	bool queued = false;
	bool overflow = false;
	bool fired = false;
	std::mutex &mutex() const;
	void retain() { references.fetch_add(1, std::memory_order_relaxed); }
	void release();
};

// The owner registry, engine callable and any queued emission retain the same record. Its address is
// the callable key, and stays unique until the last copy has gone, including copies held by GDScript.
class Registration {
	Wait *wait_ = nullptr;
	explicit Registration(Wait *p_wait) : wait_(p_wait) {}
public:
	static Registration take(Wait *p_owned) { return Registration(p_owned); }
	static Registration share(Wait *p_wait) { p_wait->retain(); return Registration(p_wait); }
	Registration(const Registration &p_other) : wait_(p_other.wait_) { if (wait_) wait_->retain(); }
	Registration(Registration &&p_other) noexcept : wait_(p_other.wait_) { p_other.wait_ = nullptr; }
	Registration &operator=(Registration p_other) noexcept { std::swap(wait_, p_other.wait_); return *this; }
	~Registration() { if (wait_) wait_->release(); }
	Wait *operator->() const { return wait_; }
	Wait &operator*() const { return *wait_; }
	Wait *get() const { return wait_; }
};
Registration new_registration();

bool watch_source(const Registration &p_wait, const godot::Signal &p_signal);
godot::Signal unwatch_source(const Registration &p_wait);
void disconnected(const Registration &p_wait);
godot::Callable listener(const Registration &p_wait, bool p_connection);
std::vector<Registration> take_ready();
void deliver(const Registration &p_wait, ArgumentView p_values);
void flush(const Registration &p_wait);

} // namespace signal_inbox
} // namespace kas3
