#include "signal_inbox.h"

#include "program.h"
#include "stream_protocol.h"

#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/core/gdextension_interface_loader.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace kas3::signal_inbox {

namespace {
struct Inbox {
	std::mutex mutex;
	std::vector<Registration> ready;
	std::atomic<bool> pending{ false };
};
Inbox &inbox() {
	static Inbox state;
	return state;
}

void wake_locked(const Registration &p_wait) {
	if (p_wait->queued) return;
	p_wait->queued = true;
	auto &state = inbox();
	std::lock_guard<std::mutex> held(state.mutex);
	state.ready.emplace_back(p_wait);
	state.pending.store(true, std::memory_order_release);
}

Arguments snapshot(const godot::Variant *const *p_args, size_t p_count) {
	Arguments result;
	result.reserve(p_count);
	for (size_t i = 0; i < p_count; ++i) {
		const auto &value = *p_args[i];
		if (value.get_type() == godot::Variant::ARRAY) {
			result.emplace_back(godot::Array(value).duplicate(true));
		} else if (value.get_type() == godot::Variant::DICTIONARY) {
			result.emplace_back(godot::Dictionary(value).duplicate(true));
		} else {
			result.push_back(value);
		}
	}
	return result;
}

void call(void *p_data, const GDExtensionConstVariantPtr *p_args, GDExtensionInt p_count, GDExtensionVariantPtr, GDExtensionCallError *r_error) {
	r_error->error = GDEXTENSION_CALL_OK;
	auto wait = Registration::share(static_cast<Wait *>(p_data));
	// Godot retains each Callable across its invocation, including one-shots disconnected before emit.
	const auto args = reinterpret_cast<const godot::Variant *const *>(p_args);
	const bool main = on_main_thread();
	// Dropping a queued Variant can free a Callable, which may reenter this inbox.
	Arguments evicted;
	std::unique_ptr<std::deque<Arguments>> overflowed;
	{
		std::lock_guard<std::mutex> held(wait->mutex());
		if (wait->closed || wait->overflow || (wait->fired && !wait->stream)) return;
		wait->fired = true;
		if (!main) {
			if (!wait->pending) wait->pending = std::make_unique<std::deque<Arguments>>();
			auto &pending = *wait->pending;
			if (wait->capacity > 0 && pending.size() >= static_cast<size_t>(wait->capacity)) {
				evicted = std::move(pending.front());
				pending.pop_front();
			} else if (pending.size() >= ir::stream_protocol::MAX_SIGNAL_BACKLOG) {
				overflowed = std::move(wait->pending);
				wait->overflow = true;
			}
			if (!wait->overflow) pending.emplace_back(snapshot(args, p_count));
			wake_locked(wait);
			return;
		}
	}
	deliver(wait, { args, nullptr, static_cast<size_t>(p_count) });
}

void free_connection(void *p_data) {
	auto wait = Registration::take(static_cast<Wait *>(p_data));
	disconnected(wait);
}
void free_key(void *p_data) { static_cast<Wait *>(p_data)->release(); }
GDExtensionBool valid(void *p_data) { return !static_cast<Wait *>(p_data)->closed.load(std::memory_order_relaxed); }
void describe(void *, GDExtensionBool *r_valid, GDExtensionStringPtr r_text) {
	*static_cast<godot::String *>(r_text) = "AS3 signal";
	*r_valid = true;
}
} // namespace

void disconnected(const Registration &p_wait) {
	std::lock_guard<std::mutex> held(p_wait->mutex());
	if (p_wait->closed || (p_wait->fired && !p_wait->stream)) return;
	p_wait->closed = true;
	wake_locked(p_wait);
}

godot::Callable listener(const Registration &p_wait, bool p_connection) {
	// Godot compares a GDExtension custom callable by its call function and userdata when given no
	// custom comparator. Rebuilding a lookup key therefore needs no extra wrapper or numeric ID.
	static char token;
	GDExtensionCallableCustomInfo2 info{};
	info.callable_userdata = p_wait.get();
	info.token = &token;
	info.call_func = &call;
	info.is_valid_func = &valid;
	info.free_func = p_connection ? &free_connection : &free_key;
	info.to_string_func = &describe;
	p_wait->retain();
	godot::Callable result;
	godot::gdextension_interface::callable_custom_create2(result._native_ptr(), &info);
	return result;
}

std::vector<Registration> take_ready() {
	auto &state = inbox();
	std::vector<Registration> ready;
	if (state.pending.load(std::memory_order_acquire)) {
		std::lock_guard<std::mutex> held(state.mutex);
		state.ready.swap(ready);
		state.pending.store(false, std::memory_order_release);
	}
	return ready;
}

} // namespace kas3::signal_inbox
