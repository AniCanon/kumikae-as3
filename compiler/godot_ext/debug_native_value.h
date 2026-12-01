#pragma once

#include "runtime.h"
#include <godot_cpp/variant/variant.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/array.hpp>
#include <functional>
#include <optional>

namespace kas3 {
struct InspectValue {
	vm::Object *object = nullptr;
	godot::Variant native;
	godot::String type;
	using Setter = std::function<bool(const godot::Variant &)>;
	Setter write;
	std::function<bool(vm::Object *)> write_object = {};
	std::function<bool()> write_undefined = {};
};
std::optional<godot::Variant> inspect_input(const godot::Variant &p_wire);
std::optional<InspectValue> inspect_query(godot::Object *p_object, const godot::Dictionary &p_method);
void clear_inspect_properties();
bool inspect_indexed(godot::Variant::Type p_type);
int64_t inspect_size(const godot::Variant &p_value);
godot::Array inspect_native_keys(const godot::Variant &p_value);
std::optional<InspectValue> inspect_native_child(const InspectValue &p_parent, const godot::Variant &p_key);
godot::String inspect_native_type(const godot::Variant &p_value);
} // namespace kas3
