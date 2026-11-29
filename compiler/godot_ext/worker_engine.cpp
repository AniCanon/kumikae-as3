// Each worker owns its own host, names, math values and decoded Images. Only explicitly allowed CPU calls enter Godot.
#include "../godot/worker_api.h"
#include "godot_worker_engine.h"

#include "godot_host.h"
#include "any.h"
#include "handles.h"

#include <godot_cpp/classes/engine.hpp>
#include <array>

#include <godot_cpp/classes/a_star2d.hpp>
#include <godot_cpp/classes/image.hpp>

namespace kas3 {
namespace {

// Filled at extension initialization. No worker enumerates the engine singleton registry.
std::array<godot::Object *, std::size(worker_api::singletons)> services{};

class WorkerHost final : public vm::NoEngine {
	GodotHost local_;

	static bool denied(std::string_view p_name, std::string *r_error) {
		*r_error = "Godot '" + std::string(p_name) + "' is unavailable in an isolated worker.";
		return false;
	}
	// The normal host converts arbitrary script objects through the main project's type tables.
	// Only the worker's primitive values and owned math handles may enter that conversion.
	static bool plain_arguments(const vm::Argument *args, size_t count, std::string *error) {
		for (size_t i = 0; i < count; ++i) {
			const auto kind = args[i].kind;
			if (kind == ir::Kind::Obj || kind == ir::Kind::Ref || (kind == ir::Kind::Any &&
					(vm::any::tag(args[i].slot) == vm::AnyTag::Object || vm::any::tag(args[i].slot) == vm::AnyTag::Godot))) {
				*error = "A Godot worker argument must be a primitive or a private math value.";
				return false;
			}
		}
		return true;
	}
	bool component(void *p_receiver, std::string_view p_name) {
		return (local_.is_class(p_receiver, "Vector3") && (p_name == "x" || p_name == "y" || p_name == "z")) ||
				(local_.is_class(p_receiver, "Vector2") && (p_name == "x" || p_name == "y")) ||
				(local_.is_class(p_receiver, "Color") && (p_name == "r" || p_name == "g" || p_name == "b" || p_name == "a"));
	}

public:
	void *copy(void *p_value) override { return local_.copy(p_value); }
	void drop(void *p_value) override { local_.drop(p_value); }
	void *boxed(ir::Bare type, vm::Slot value, std::string *error) override {
		return type == ir::Bare::Vector2 ? local_.boxed(type, value, error) : NoEngine::boxed(type, value, error);
	}
	bool unboxed(ir::Bare type, void *handle, vm::Slot *out) override {
		return type == ir::Bare::Vector2 && local_.unboxed(type, handle, out);
	}
	bool assign(void *p_to, const void *p_from) override { return local_.assign(p_to, p_from); }
	bool present(void *p_value) override { return local_.present(p_value); }
	bool is_class(void *p_value, std::string_view p_class) override { return local_.is_class(p_value, p_class); }
	const void *worker_resource_identity(void *p_value) override {
		const auto &value = *static_cast<godot::Variant *>(p_value);
		auto *object = value.get_validated_object();
		if (!godot::Object::cast_to<godot::Image>(object) && !godot::Object::cast_to<godot::AStar2D>(object)) return {};
		return object;
	}
	std::shared_ptr<void> worker_resource(void *p_value, uint32_t p_uses) override {
		const auto &value = *static_cast<godot::Variant *>(p_value);
		auto *object = godot::Object::cast_to<godot::RefCounted>(value.get_validated_object());
		if (!object || object->get_reference_count() != static_cast<int64_t>(p_uses)) return {};
		return { make_handle(value), [](void *p) { free_handle(static_cast<godot::Variant *>(p)); } };
	}
	bool pack_worker_value(ir::Kind kind, void *handle, std::vector<uint8_t> &bytes) override {
		return local_.pack_worker_value(kind, handle, bytes);
	}
	bool unpack_worker_value(ir::Kind kind, const uint8_t *data, size_t size, void *&out) override {
		return local_.unpack_worker_value(kind, data, size, out);
	}
	void *construct(std::string_view name, const vm::Argument *args, size_t count, std::string *error) override {
		if (worker_api::value(name) || (name == "AStar2D" && count == 0)) {
			return plain_arguments(args, count, error) ? local_.construct(name, args, count, error) : nullptr;
		}
		denied(name, error);
		return nullptr;
	}
	void *singleton(std::string_view type, std::string *error) override {
		for (size_t i = 0; i < services.size(); ++i) {
			if (worker_api::singletons[i] == type && services[i]) return make_handle(services[i]);
		}
		denied(type, error);
		return nullptr;
	}
	bool get(void *receiver, std::string_view name, const vm::Wanted &wanted, vm::Slot *out, std::string *error) override {
		return component(receiver, name) ? local_.get(receiver, name, wanted, out, error) : denied(name, error);
	}
	bool set(void *receiver, std::string_view name, const vm::Argument &value, std::string *error) override {
		if (!plain_arguments(&value, 1, error)) return false;
		return component(receiver, name) ? local_.set(receiver, name, value, error) : denied(name, error);
	}
	bool call(void *receiver, std::string_view name, const vm::Argument *args, size_t count,
			const vm::Wanted &wanted, vm::Slot *out, std::string *error) override {
		if (!plain_arguments(args, count, error)) return false;
		const auto &handle = *static_cast<godot::Variant *>(receiver);
		const auto type = value_name(handle.get_type());
		if (worker_api::contains(worker_api::packed_types, type)) {
			for (auto method : { "size", "is_empty", "resize", "get", "set", "push_back", "append", "duplicate", "clear", "fill" })
				if (method == name) return local_.call(receiver, name, args, count, wanted, out, error);
		}
		for (size_t i = 0; i < services.size(); ++i) {
			if (handle.get_type() == godot::Variant::OBJECT && services[i] && handle.get_validated_object() == services[i] &&
					worker_api::allows(worker_api::singletons[i], name, true)) return local_.call(receiver, name, args, count, wanted, out, error);
		}
		bool allowed = (type == "Vector2" || type == "Vector3") && name == "length";
		if (local_.is_class(receiver, "AStar2D")) {
			for (auto method : { "add_point", "connect_points", "has_point", "get_instance_id", "get_point_position", "get_point_count", "get_id_path", "get_point_path" })
				allowed |= name == method;
		}
		if (local_.is_class(receiver, "Image")) {
			for (auto method : { "fill", "set_pixel", "get_pixel", "get_instance_id", "get_width", "get_height" }) allowed |= name == method;
		}
		return allowed ? local_.call(receiver, name, args, count, wanted, out, error) : denied(name, error);
	}
	bool call_static(std::string_view type, std::string_view method, const vm::Argument *args, size_t count,
			const vm::Wanted &wanted, vm::Slot *out, std::string *error) override {
		if (!plain_arguments(args, count, error)) return false;
		const auto name = method.substr(0, method.find(' '));
		if (worker_api::allows(type, name, true)) return local_.call_static(type, method, args, count, wanted, out, error);
		if (type != "Image" || name != "create_empty" || count != 4 ||
				args[2].slot.bits || args[3].slot.i != godot::Image::FORMAT_RGBA8) return denied(method, error);
		return local_.call_static(type, method, args, count, wanted, out, error);
	}
};

} // namespace

void prepare_worker_singletons() {
	auto *engine = godot::Engine::get_singleton();
	for (size_t i = 0; i < services.size(); ++i) {
		const godot::StringName type(worker_api::singletons[i].data());
		services[i] = engine->has_singleton(type) ? engine->get_singleton(type) : nullptr;
	}
}

std::unique_ptr<vm::NoEngine> make_godot_worker_engine() { return std::make_unique<WorkerHost>(); }

} // namespace kas3
