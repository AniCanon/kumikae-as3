// Each worker owns its own host, names, math values and decoded Images. Only explicitly allowed CPU calls enter Godot.
#include "godot_worker_engine.h"

#include "godot_host.h"
#include "any.h"

#include <godot_cpp/classes/image.hpp>

namespace kas3 {
namespace {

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
		return (local_.is_class(p_receiver, "Vector2") && (p_name == "x" || p_name == "y")) ||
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
	bool pack_worker_value(ir::Kind kind, void *handle, std::vector<uint8_t> &bytes) override {
		return local_.pack_worker_value(kind, handle, bytes);
	}
	bool unpack_worker_value(ir::Kind kind, const uint8_t *data, size_t size, void *&out) override {
		return local_.unpack_worker_value(kind, data, size, out);
	}
	void *construct(std::string_view name, const vm::Argument *args, size_t count, std::string *error) override {
		if (name == "Vector2" || name == "Color") {
			return plain_arguments(args, count, error) ? local_.construct(name, args, count, error) : nullptr;
		}
		denied(name, error);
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
		bool allowed = local_.is_class(receiver, "Vector2") && name == "length";
		if (local_.is_class(receiver, "Image")) {
			for (auto method : { "fill", "set_pixel", "get_pixel", "get_width", "get_height" }) allowed |= name == method;
		}
		return allowed ? local_.call(receiver, name, args, count, wanted, out, error) : denied(name, error);
	}
	bool call_static(std::string_view type, std::string_view method, const vm::Argument *args, size_t count,
			const vm::Wanted &wanted, vm::Slot *out, std::string *error) override {
		if (!plain_arguments(args, count, error)) return false;
		if (type != "Image" || method.substr(0, method.find(' ')) != "create_empty" || count != 4 ||
				args[2].slot.bits || args[3].slot.i != godot::Image::FORMAT_RGBA8) return denied(method, error);
		return local_.call_static(type, method, args, count, wanted, out, error);
	}
};

} // namespace

std::unique_ptr<vm::NoEngine> make_godot_worker_engine() { return std::make_unique<WorkerHost>(); }

} // namespace kas3
