#include "signal_inbox.h"

#include "program.h"
#include "stream_protocol.h"

#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace kas3::signal_inbox {

namespace {
struct Inbox {
	std::mutex mutex;
	std::vector<std::weak_ptr<Wait>> ready;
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

Arguments snapshot(const godot::Variant **p_args, int p_count) {
	Arguments result;
	result.reserve(p_count);
	for (int i = 0; i < p_count; ++i) {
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

// Store no owning copy of this callable in the registry. Dropping Godot's connection wakes the waiter,
// including when the emitter is freed. To disconnect, reconstruct its stable comparison key.
class Continuation final : public godot::CallableCustom {
	std::weak_ptr<Wait> wait_;
	uint64_t id_;
	bool connection_;

public:
	Continuation(const Registration &p_wait, bool p_connection) : wait_(p_wait), id_(p_wait->id), connection_(p_connection) {}
	~Continuation() override {
		if (!connection_) return;
		if (auto wait = wait_.lock()) {
			disconnected(wait);
		}
	}
	uint32_t hash() const override { return static_cast<uint32_t>(id_ ^ (id_ >> 32)); }
	godot::String get_as_text() const override { return "AS3 signal"; }
	CompareEqualFunc get_compare_equal_func() const override {
		return [](const CallableCustom *a, const CallableCustom *b) {
			return static_cast<const Continuation *>(a)->id_ == static_cast<const Continuation *>(b)->id_;
		};
	}
	CompareLessFunc get_compare_less_func() const override {
		return [](const CallableCustom *a, const CallableCustom *b) {
			return static_cast<const Continuation *>(a)->id_ < static_cast<const Continuation *>(b)->id_;
		};
	}
	bool is_valid() const override { return !wait_.expired(); }
	godot::ObjectID get_object() const override { return {}; }

	void call(const godot::Variant **p_args, int p_count, godot::Variant &, GDExtensionCallError &r_error) const override {
		r_error.error = GDEXTENSION_CALL_OK;
		auto wait = wait_.lock();
		if (!wait) return;
		const bool main = on_main_thread();
		{
			std::lock_guard<std::mutex> held(wait->mutex);
			if (wait->closed || wait->overflow || (wait->fired && !wait->stream)) return;
			wait->fired = true;
			if (!main) {
				if (!wait->pending) wait->pending = std::make_unique<std::deque<Arguments>>();
				auto &pending = *wait->pending;
				if (wait->capacity > 0 && pending.size() >= static_cast<size_t>(wait->capacity)) {
					pending.pop_front();
				} else if (pending.size() >= ir::stream_protocol::MAX_SIGNAL_BACKLOG) {
					pending.clear();
					wait->overflow = true;
				}
				if (!wait->overflow) pending.emplace_back(snapshot(p_args, p_count));
				wake_locked(wait);
				return;
			}
		}
		deliver(wait, { p_args, nullptr, static_cast<size_t>(p_count) });
	}
};
} // namespace

void disconnected(const Registration &p_wait) {
	std::lock_guard<std::mutex> held(p_wait->mutex);
	if (p_wait->closed || (p_wait->fired && !p_wait->stream)) return;
	p_wait->closed = true;
	wake_locked(p_wait);
}

godot::Callable listener(const Registration &p_wait, bool p_connection) {
	return godot::Callable(memnew(Continuation(p_wait, p_connection)));
}

std::vector<std::weak_ptr<Wait>> take_ready() {
	auto &state = inbox();
	std::vector<std::weak_ptr<Wait>> ready;
	if (state.pending.load(std::memory_order_acquire)) {
		std::lock_guard<std::mutex> held(state.mutex);
		state.ready.swap(ready);
		state.pending.store(false, std::memory_order_release);
	}
	return ready;
}

} // namespace kas3::signal_inbox
