#if !defined(__EMSCRIPTEN__) && (defined(KAS3_MOBILE_SOURCE_DEBUGGER) || (!defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(KAS3_RUNTIME_ONLY)))
#include "debug_native_value.h"
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/core/object.hpp>

using namespace godot;
namespace kas3 {
bool inspect_indexed(Variant::Type p_type) {
	return p_type == Variant::ARRAY || (p_type >= Variant::PACKED_BYTE_ARRAY && p_type < Variant::VARIANT_MAX);
}

int64_t inspect_size(const Variant &p_value) {
	return static_cast<int64_t>(Variant(p_value).call("size"));
}

String inspect_native_type(const Variant &p_value) {
	if (p_value.get_type() == Variant::OBJECT) {
		auto *object = p_value.get_validated_object();
		return object ? String(object->get_class()) : String("null");
	}
	if (p_value.get_type() == Variant::NIL) return "null";
	if (p_value.get_type() == Variant::BOOL) return "Boolean";
	if (p_value.get_type() == Variant::INT) return "Int64";
	if (p_value.get_type() == Variant::FLOAT) return "Number";
	return Variant::get_type_name(p_value.get_type());
}

Array inspect_native_keys(const Variant &p_value) {
	Array keys;
	if (p_value.get_type() == Variant::DICTIONARY) return Dictionary(p_value).keys();
	if (p_value.get_type() == Variant::OBJECT) {
		auto *obj = p_value.get_validated_object();
		if (!obj) return keys;
		auto *db = ClassDBSingleton::get_singleton();
		const auto properties = db->class_get_property_list(obj->get_class());
		for (int64_t i = 0; i < properties.size(); ++i) {
			const Dictionary property = properties[i];
			const int64_t usage = property["usage"];
			if (usage & (PROPERTY_USAGE_CATEGORY | PROPERTY_USAGE_GROUP | PROPERTY_USAGE_SUBGROUP | PROPERTY_USAGE_INTERNAL)) continue;
			const String name = property["name"];
			if (db->class_get_property_getter(obj->get_class(), name).is_empty()) continue;
			keys.push_back(name.to_camel_case());
		}
	} else if (p_value.get_type() >= Variant::VECTOR2 && p_value.get_type() <= Variant::COLOR) {
		// Godot exposes has_member for builtins to extensions. List their value components without calling methods.
		for (const char *key : { "x", "y", "z", "w", "r", "g", "b", "a", "position", "size", "end", "origin", "basis", "normal", "d" }) {
			if (Variant::has_member(p_value.get_type(), key)) keys.push_back(key);
		}
	}
	return keys;
}

static bool assignable(Variant::Type p_type, const Variant &p_value) {
	const auto incoming = p_value.get_type();
	if (p_type == incoming || p_type == Variant::NIL) return true;
	if (p_type == Variant::FLOAT && incoming == Variant::INT) return true;
	if (p_type == Variant::STRING_NAME || p_type == Variant::NODE_PATH) return incoming == Variant::STRING;
	return p_type == Variant::OBJECT && incoming == Variant::NIL;
}

static std::optional<InspectValue> native_property(Object *p_object, const String &p_key) {
	if (!p_object) return {};
	auto *db = ClassDBSingleton::get_singleton();
	const StringName klass = p_object->get_class();
	const StringName key = p_key.to_snake_case();
	if (db->class_get_property_getter(klass, key).is_empty()) return {};
	Variant value = db->class_get_property(p_object, key);
	InspectValue result{ nullptr, value, inspect_native_type(value), {} };
	if (!db->class_get_property_setter(klass, key).is_empty()) {
		result.write = [db, p_object, key, type = value.get_type()](const Variant &v) {
			return assignable(type, v) && db->class_set_property(p_object, key, v) == OK;
		};
	}
	return result;
}

std::optional<InspectValue> inspect_native_child(const InspectValue &p_parent, const Variant &p_key) {
	Variant holder = p_parent.native;
	const auto type = holder.get_type();
	if (p_key.get_type() == Variant::DICTIONARY) return type == Variant::OBJECT ? inspect_query(holder.get_validated_object(), p_key) : std::nullopt;
	if (type == Variant::OBJECT && p_key.get_type() == Variant::STRING) return native_property(holder.get_validated_object(), p_key);
	bool valid = false;
	Variant value;
	if (type == Variant::DICTIONARY && Dictionary(holder).has(p_key)) {
		value = Dictionary(holder)[p_key];
		valid = true;
	} else if (inspect_indexed(type) && p_key.get_type() == Variant::INT) {
		if (static_cast<int64_t>(p_key) < 0 || static_cast<int64_t>(p_key) >= inspect_size(holder)) return {};
		bool oob = false;
		value = holder.get_indexed(p_key, valid, oob);
		valid = valid && !oob;
	} else if (p_key.get_type() == Variant::STRING && Variant::has_member(type, p_key)) {
		value = holder.get_named(p_key, valid);
	} else if (inspect_indexed(type) && p_key.get_type() == Variant::STRING && String(p_key) == "length") {
		return InspectValue{ nullptr, inspect_size(holder), "int", {} };
	}
	if (!valid) return {};
	InspectValue result{ nullptr, value, inspect_native_type(value), {} };
	if (p_parent.write || type == Variant::ARRAY || type == Variant::DICTIONARY) {
		result.write = [holder, type, p_key, actual = value.get_type(), commit = p_parent.write](const Variant &v) mutable {
			if (type != Variant::ARRAY && type != Variant::DICTIONARY && !assignable(actual, v)) return false;
			bool changed = false;
			holder.set(p_key, v, &changed);
			if (!changed) return false;
			return (type == Variant::ARRAY || type == Variant::DICTIONARY) || (commit && commit(holder));
		};
	}
	return result;
}
} // namespace kas3
#endif
