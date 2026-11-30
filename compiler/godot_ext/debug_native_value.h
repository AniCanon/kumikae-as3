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
};
bool inspect_indexed(godot::Variant::Type p_type);
int64_t inspect_size(const godot::Variant &p_value);
godot::Array inspect_native_keys(const godot::Variant &p_value);
std::optional<InspectValue> inspect_native_child(const InspectValue &p_parent, const godot::Variant &p_key);
godot::String inspect_native_type(const godot::Variant &p_value);
} // namespace kas3
