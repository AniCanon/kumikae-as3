// A Godot signal listener settles a Task or feeds a buffered Stream on its interpreter's thread.
#include "godot_host.h"
#include "signal_inbox.h"

#include "any.h"
#include "async_protocol.h"
#include "fields.h"
#include "interpreter.h"
#include "library.h"
#include "program.h"
#include "stream_protocol.h"

#include <godot_cpp/core/object.hpp>

namespace kas3 {
namespace signal_inbox {
namespace {

auto &waits() {
	static std::unordered_map<vm::Object *, Registration> registrations;
	return registrations;
}

std::optional<vm::Slot> payload(vm::Interpreter &p_vm, const ir::Field &p_field, ArgumentView p_arguments) {
	const auto p_kind = p_field.kind;
	if (!p_arguments.count) {
		return p_kind == ir::Kind::Any ? vm::any::null() : vm::Slot{};
	}
	if (p_arguments.count == 1) {
		if (p_kind == ir::Kind::Any) return untyped_from_variant(p_arguments[0]);
		if (!arrives(p_kind, p_field.engine_type, p_arguments[0])) return std::nullopt;
		return from_variant(p_kind, p_arguments[0]);
	}
	const uint32_t klass = p_vm.module().array_class;
	if ((p_kind != ir::Kind::Any && p_kind != ir::Kind::Obj) || klass >= p_vm.module().classes.size()) {
		return std::nullopt;
	}
	auto *array = vm::new_vector_of(p_vm.module().classes[klass], klass, static_cast<uint32_t>(p_arguments.count), false, p_vm.heap().list_for(klass));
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

void fail(const Registration &p_wait, bool p_overflow) {
	auto &vm = *p_wait->vm;
	const char *message = p_overflow ? "Signal stream backlog exceeded 65536 values." : "Cannot convert the emitted signal arguments.";
	const auto klass = p_overflow ? vm.module().range_error_class : vm.module().type_error_class;
	auto *object = vm::new_error(vm.heap(), klass, vm::new_string(message));
	const auto error = object ? vm::any::object(object) : vm::any::string(vm::new_string(message));
	if (p_wait->stream) vm.fail_stream(p_wait->recipient, error);
	else if (p_wait->frame_field != ir::NONE) vm.deliver_frame_signal(p_wait->recipient, true, error);
	else vm.settle_task(p_wait->recipient, true, error);
	vm.discard(ir::Kind::Any, error);
}

bool connect(vm::Interpreter &p_vm, vm::Object *p_recipient, void *p_signal, bool p_stream, int32_t p_capacity, uint32_t p_field = ir::NONE) {
	const auto *value = static_cast<const godot::Variant *>(p_signal);
	if (!on_main_thread() || !value || value->get_type() != godot::Variant::SIGNAL || waits().count(p_recipient)) return false;
	auto wait = new_registration();
	wait->vm = &p_vm;
	wait->stream = p_stream;
	wait->capacity = p_capacity;
	wait->frame_field = p_field;
	auto signal = static_cast<godot::Signal>(*value);
	if (!watch_source(wait, signal)) return false;
	if (signal.connect(listener(wait, true), p_stream ? 0 : godot::Object::CONNECT_ONE_SHOT) != godot::OK) {
		unwatch_source(wait);
		return false;
	}
	vm::retain(p_recipient);
	wait->recipient = p_recipient; // A rejected connection can already have a notification in the inbox.
	waits().emplace(p_recipient, std::move(wait));
	return true;
}

void drop(vm::Object *p_recipient) {
	auto entry = waits().extract(p_recipient);
	if (entry.empty()) return;
	auto &wait = entry.mapped();
	wait->recipient = nullptr;
	auto signal = unwatch_source(wait);
	std::unique_ptr<std::deque<Arguments>> discarded;
	{
		std::lock_guard<std::mutex> held(wait->mutex());
		wait->closed = true;
		discarded.swap(wait->pending);
	}
	if (signal.get_object_id() && godot::ObjectDB::get_instance(signal.get_object_id())) {
		const godot::Callable key = listener(wait, false);
		if (signal.is_connected(key)) signal.disconnect(key);
	}
	wait->vm->release_object(p_recipient);
}

} // namespace

void deliver(const Registration &p_wait, ArgumentView p_values) {
	if (!p_wait->recipient) return;
	auto &vm = *p_wait->vm;
	auto *recipient = p_wait->recipient;
	vm::retain(recipient);
	const auto index = p_wait->frame_field != ir::NONE ? p_wait->frame_field : p_wait->stream ? static_cast<uint32_t>(ir::stream_protocol::CURRENT) : ir::async_protocol::RESULT;
	const auto &field = vm.module().classes[recipient->klass].fields[index];
	const auto result = payload(vm, field, p_values);
	if (!result) {
		fail(p_wait, false);
	} else {
		if (p_wait->stream) vm.emit_stream(recipient, *result);
		else if (p_wait->frame_field != ir::NONE) vm.deliver_frame_signal(recipient, false, *result);
		else vm.settle_task(recipient, false, *result);
		vm.discard(field.kind, *result);
	}
	if (!p_wait->stream) drop(recipient);
	vm.release_object(recipient);
	vm.resume_tasks();
}

void flush(const Registration &p_wait) {
	std::unique_ptr<std::deque<Arguments>> pending;
	bool closed, overflow;
	{
		std::lock_guard<std::mutex> held(p_wait->mutex());
		pending.swap(p_wait->pending);
		closed = p_wait->closed;
		overflow = p_wait->overflow;
		p_wait->queued = false;
	}
	if (p_wait->recipient && overflow) fail(p_wait, true);
	if (pending) for (const auto &values : *pending) deliver(p_wait, { nullptr, &values, values.size() });
	if (p_wait->recipient && closed) {
		if (p_wait->stream) p_wait->vm->end_stream(p_wait->recipient);
		else p_wait->vm->cancel_task(p_wait->recipient);
	}
}

} // namespace signal_inbox

bool GodotHost::await_signal(vm::Interpreter &p_vm, vm::Object *p_task, void *p_signal) {
	return signal_inbox::connect(p_vm, p_task, p_signal, false, 0);
}

bool GodotHost::await_frame_signal(vm::Interpreter &p_vm, vm::Object *p_frame, void *p_signal, uint32_t p_field) {
	return signal_inbox::connect(p_vm, p_frame, p_signal, false, 0, p_field);
}

bool GodotHost::stream_signal(vm::Interpreter &p_vm, vm::Object *p_stream, void *p_signal, int32_t p_capacity) {
	return signal_inbox::connect(p_vm, p_stream, p_signal, true, p_capacity);
}

void GodotHost::drop_signal_wait(vm::Object *p_task) { signal_inbox::drop(p_task); }
void GodotHost::drop_signal_stream(vm::Object *p_stream) { signal_inbox::drop(p_stream); }

void GodotHost::move_signal_wait(vm::Object *p_old, vm::Interpreter &p_fresh, vm::Object *p_new) {
	auto &waits = signal_inbox::waits();
	auto entry = waits.extract(p_old);
	if (entry.empty()) return;
	auto &wait = *entry.mapped();
	vm::retain(p_new);
	wait.vm->release_object(p_old);
	wait.vm = &p_fresh;
	wait.recipient = p_new;
	entry.key() = p_new;
	waits.insert(std::move(entry));
}

void GodotHost::drain_signal_waits() {
	for (auto &entry : signal_inbox::take_ready()) {
		signal_inbox::flush(entry);
	}
}

} // namespace kas3
