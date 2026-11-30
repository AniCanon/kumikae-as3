#if !defined(__EMSCRIPTEN__) && (defined(KAS3_MOBILE_SOURCE_DEBUGGER) || (!defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(KAS3_RUNTIME_ONLY)))
#include "debug_native_value.h"
#include <cmath>
#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/node3d.hpp>

using namespace godot;
namespace kas3 {
std::optional<Variant> inspect_input(const Variant &p_wire) {
	if (p_wire.get_type() == Variant::DICTIONARY) {
		const Dictionary wrapper = p_wire;
		const String digits = wrapper.get("integer", "");
		if (!digits.is_valid_int() || String::num_int64(digits.to_int()) != digits) return {};
		return Variant(digits.to_int());
	}
	if (p_wire.get_type() > Variant::STRING) return {};
	return p_wire;
}

namespace {
std::optional<Variant> query(Object *p_object, const String &p_name, const Array &p_args) {
	const int64_t count = p_args.size();
	if (p_name == "getClass" && count == 0) return Variant(String(p_object->get_class()));
	if (p_name == "isClass" && count == 1 && p_args[0].get_type() == Variant::STRING) return Variant(p_object->is_class(p_args[0]));
	const auto *node = Object::cast_to<Node>(p_object);
	if (!node) return {};
	if (p_name == "getChildCount" && (count == 0 || (count == 1 && p_args[0].get_type() == Variant::BOOL))) {
		return Variant(node->get_child_count(count == 1 && static_cast<bool>(p_args[0])));
	}
	if (p_name == "getChild" && (count == 1 || (count == 2 && p_args[1].get_type() == Variant::BOOL))) {
		const auto index = inspect_input(p_args[0]);
		if (!index || (index->get_type() != Variant::INT && index->get_type() != Variant::FLOAT)) return {};
		if (index->get_type() == Variant::FLOAT) {
			const double number = *index;
			if (!std::isfinite(number) || number < INT32_MIN || number > INT32_MAX || std::trunc(number) != number) return {};
		}
		const int64_t i = *index;
		const bool internal = count == 2 && static_cast<bool>(p_args[1]);
		const auto length = node->get_child_count(internal);
		if (i < -length || i >= length) return {};
		return Variant(node->get_child(static_cast<int32_t>(i), internal));
	}
	if (p_name == "getParent" && count == 0) return Variant(node->get_parent());
	if (p_name == "getName" && count == 0) return Variant(String(node->get_name()));
	if (p_name == "isInsideTree" && count == 0) return Variant(node->is_inside_tree());
	if (p_name == "getPath" && count == 0 && node->is_inside_tree()) return Variant(node->get_path());
	if (count == 1 && p_args[0].get_type() == Variant::STRING) {
		if (p_name == "hasNode") return Variant(node->has_node(NodePath(String(p_args[0]))));
		if (p_name == "getNodeOrNull") return Variant(node->get_node_or_null(NodePath(String(p_args[0]))));
	}
	if (p_name == "isVisibleInTree" && count == 0) {
		if (const auto *item = Object::cast_to<CanvasItem>(p_object)) return Variant(item->is_visible_in_tree());
		if (const auto *item = Object::cast_to<Node3D>(p_object)) return Variant(item->is_visible_in_tree());
	}
	return {};
}
} // namespace

std::optional<InspectValue> inspect_query(Object *p_object, const Dictionary &p_method) {
	if (!p_object || p_method.get("method", {}).get_type() != Variant::STRING || p_method.get("args", {}).get_type() != Variant::ARRAY) return {};
	// Call selected native MethodBinds via their generated const wrappers. Script overrides and arbitrary
	// method calls can resume the paused VM or mutate game state merely by refreshing the Watches pane.
	auto value = query(p_object, p_method["method"], p_method["args"]);
	if (!value) return {};
	if (value->get_type() == Variant::OBJECT && !value->get_validated_object()) *value = Variant();
	return InspectValue{ nullptr, *value, inspect_native_type(*value), {} };
}
} // namespace kas3
#endif
