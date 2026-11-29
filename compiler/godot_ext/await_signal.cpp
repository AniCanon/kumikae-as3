// One-shot signals retain their task until emission, cancellation, or removal on reload.
#include "godot_host.h"

#include "any.h"
#include "async_protocol.h"
#include "fields.h"
#include "interpreter.h"
#include "program.h"

#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable_custom.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/signal.hpp>

#include <functional>
#include <mutex>

namespace kas3 {
namespace {

struct Wait {
	vm::Interpreter *vm = nullptr;
	vm::Object *task = nullptr;
	godot::Signal signal;
	godot::Callable callable;
	std::mutex mutex; // Only the copied payload is touched by the emitting thread.
	bool emitted = false;
	std::vector<godot::Variant> arguments;
};

// The main thread owns registrations across project generations. A queued foreign emission reaches the
// replacement task through the registration after migration and never accesses an interpreter off-thread.
auto &waits() {
	static std::unordered_map<vm::Object *, std::shared_ptr<Wait>> registrations;
	return registrations;
}

std::optional<vm::Slot> payload(vm::Interpreter &p_vm, ir::Kind p_kind, const std::vector<godot::Variant> &p_arguments) {
	if (p_arguments.empty()) {
		return p_kind == ir::Kind::Any ? vm::any::null() : vm::Slot{};
	}
	if (p_arguments.size() == 1) {
		return p_kind == ir::Kind::Any ? untyped_from_variant(p_arguments.front()) : from_variant(p_kind, p_arguments.front());
	}
	const uint32_t klass = p_vm.module().array_class;
	if ((p_kind != ir::Kind::Any && p_kind != ir::Kind::Obj) || klass >= p_vm.module().classes.size()) {
		return std::nullopt;
	}
	auto *array = vm::new_vector_of(p_vm.module().classes[klass], klass, static_cast<uint32_t>(p_arguments.size()), false, p_vm.heap().list_for(klass));
	if (!array) {
		return std::nullopt;
	}
	for (uint32_t i = 0; i < array->length; ++i) {
		auto value = untyped_from_variant(p_arguments[i]);
		if (!value) {
			p_vm.release_object(array);
			return std::nullopt;
		}
		vm::set_place(array, i, *value);
	}
	vm::Slot result{};
	result.p = array;
	return p_kind == ir::Kind::Any ? vm::any::object(array) : result;
}

void deliver(const std::shared_ptr<Wait> &p_wait) {
	if (!p_wait->task) {
		return;
	}
	std::vector<godot::Variant> arguments;
	{
		std::lock_guard<std::mutex> lock(p_wait->mutex);
		if (!p_wait->emitted) {
			return;
		}
		arguments.swap(p_wait->arguments);
	}
	auto &vm = *p_wait->vm;
	auto *task = p_wait->task;
	vm::retain(task);
	vm.heap().source.drop_signal_wait(task);
	const ir::Kind kind = vm.module().classes[task->klass].fields[ir::async_protocol::RESULT].kind;
	const auto result = payload(vm, kind, arguments);
	if (result) {
		vm.settle_task(task, false, *result);
		vm.discard(kind, *result);
	} else {
		auto error = vm::any::string(vm::new_string("Cannot convert the emitted signal arguments."));
		vm.settle_task(task, true, error);
		vm.discard(ir::Kind::Any, error);
	}
	vm.release_object(task);
	vm.resume_tasks();
}

class SignalContinuation final : public godot::CallableCustom {
	std::weak_ptr<Wait> wait_;

public:
	explicit SignalContinuation(const std::shared_ptr<Wait> &p_wait) : wait_(p_wait) {}
	uint32_t hash() const override { return static_cast<uint32_t>(std::hash<const void *>{}(this)); }
	godot::String get_as_text() const override { return "AS3 await"; }
	CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom *a, const CallableCustom *b) { return a == b; }; }
	CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom *a, const CallableCustom *b) { return std::less<const CallableCustom *>{}(a, b); }; }
	bool is_valid() const override { return !wait_.expired(); }
	godot::ObjectID get_object() const override { return {}; }

	void call(const godot::Variant **p_args, int p_count, godot::Variant &, GDExtensionCallError &r_error) const override {
		r_error.error = GDEXTENSION_CALL_OK;
		auto wait = wait_.lock();
		if (!wait) {
			return;
		}
		const bool main = on_main_thread();
		{
			std::lock_guard<std::mutex> lock(wait->mutex);
			if (wait->emitted) {
				return;
			}
			wait->emitted = true;
			for (int i = 0; i < p_count; ++i) {
				const auto &value = *p_args[i];
				if (!main && value.get_type() == godot::Variant::ARRAY) {
					wait->arguments.emplace_back(godot::Array(value).duplicate(true));
				} else if (!main && value.get_type() == godot::Variant::DICTIONARY) {
					wait->arguments.emplace_back(godot::Dictionary(value).duplicate(true));
				} else {
					wait->arguments.push_back(value);
				}
			}
		}
		if (main) {
			deliver(wait);
		}
	}
};
} // namespace

bool GodotHost::await_signal(vm::Interpreter &p_vm, vm::Object *p_task, void *p_signal) {
	const auto *value = static_cast<const godot::Variant *>(p_signal);
	if (!on_main_thread() || !value || value->get_type() != godot::Variant::SIGNAL || waits().count(p_task)) {
		return false;
	}
	auto wait = std::make_shared<Wait>();
	wait->vm = &p_vm;
	wait->task = p_task;
	wait->signal = static_cast<godot::Signal>(*value);
	if (!godot::ObjectDB::get_instance(wait->signal.get_object_id())) {
		return false;
	}
	wait->callable = godot::Callable(memnew(SignalContinuation(wait)));
	if (wait->signal.connect(wait->callable, godot::Object::CONNECT_ONE_SHOT) != godot::OK) {
		return false;
	}
	vm::retain(p_task);
	waits().emplace(p_task, std::move(wait));
	return true;
}

void GodotHost::drop_signal_wait(vm::Object *p_task) {
	auto entry = waits().extract(p_task);
	if (entry.empty()) {
		return;
	}
	auto &wait = *entry.mapped();
	wait.task = nullptr;
	if (godot::ObjectDB::get_instance(wait.signal.get_object_id()) && wait.signal.is_connected(wait.callable)) {
		wait.signal.disconnect(wait.callable);
	}
	wait.vm->release_object(p_task);
}

void GodotHost::move_signal_wait(vm::Object *p_old, vm::Interpreter &p_fresh, vm::Object *p_new) {
	auto entry = waits().extract(p_old);
	if (!entry.empty()) {
		auto &wait = *entry.mapped();
		vm::retain(p_new);
		wait.vm->release_object(p_old);
		wait.vm = &p_fresh;
		wait.task = p_new;
		entry.key() = p_new;
		waits().insert(std::move(entry));
	}
}

void GodotHost::drain_signal_waits(vm::Interpreter &p_vm) {
	std::vector<std::shared_ptr<Wait>> ready;
	for (const auto &[task, wait] : waits()) {
		if (wait->vm == &p_vm) {
			std::lock_guard<std::mutex> lock(wait->mutex);
			if (wait->emitted || !godot::ObjectDB::get_instance(wait->signal.get_object_id())) {
				ready.push_back(wait);
			}
		}
	}
	for (const auto &wait : ready) {
		if (!wait->task) {
			continue;
		}
		bool emitted;
		{
			std::lock_guard<std::mutex> lock(wait->mutex);
			emitted = wait->emitted;
		}
		if (emitted) {
			deliver(wait);
		} else {
			p_vm.cancel_task(wait->task);
		}
	}
}

} // namespace kas3
