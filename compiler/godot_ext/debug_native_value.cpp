#if !defined(__EMSCRIPTEN__) && (defined(KAS3_MOBILE_SOURCE_DEBUGGER) || (!defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(KAS3_RUNTIME_ONLY)))
#include "debug_native_value.h"
#include "debug_property_names.gen.h"
#include <algorithm>
#include <iterator>
#include <string_view>
#include <godot_cpp/templates/hash_map.hpp>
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

namespace {
struct NativeProperties {
	Array names;
	Dictionary by_name;
};
std::optional<HashMap<StringName, NativeProperties>> classes;

String property_name(const String &p_native, const String &p_fallback) {
	const CharString bytes = p_native.utf8();
	const std::string_view name(bytes.get_data(), bytes.length());
	const auto end = std::end(DEBUG_PROPERTY_NAMES);
	const auto found = std::lower_bound(std::begin(DEBUG_PROPERTY_NAMES), end, name,
			[](const DebugPropertyName &p_entry, std::string_view p_name) { return p_entry.native < p_name; });
	return found != end && found->native == name ? String(found->as3) : p_fallback;
}

NativeProperties native_properties(const StringName &p_class) {
	if (!classes) classes.emplace();
	if (const auto *found = classes->getptr(p_class)) return *found;
	NativeProperties result;
	auto *db = ClassDBSingleton::get_singleton();
	const auto properties = db->class_get_property_list(p_class);
	for (int64_t i = 0; i < properties.size(); ++i) {
		const Dictionary property = properties[i];
		const int64_t usage = property["usage"];
		if (usage & (PROPERTY_USAGE_CATEGORY | PROPERTY_USAGE_GROUP | PROPERTY_USAGE_SUBGROUP | PROPERTY_USAGE_INTERNAL)) continue;
		const StringName name = property["name"];
		const auto getter = db->class_get_property_getter(p_class, name);
		// Indexed accessors dispatch through Object.callp in Godot, including user overrides.
		if (getter.is_empty() || db->class_get_method_argument_count(p_class, getter) != 0) continue;
		const String camel = String(name).to_camel_case();
		const String shown = property_name(name, camel);
		result.names.push_back(shown);
		result.by_name[shown] = property;
		// Accept raw engine names and names Rider displayed before using the generated AS3 spellings.
		if (shown != name) result.by_name[name] = property;
		if (camel != shown && camel != name) result.by_name[camel] = property;
	}
	classes->insert(p_class, result);
	return result;
}

bool compatible_object(const Variant &p_value, const StringName &p_class) {
	if (p_class.is_empty() || p_value.get_type() == Variant::NIL) return true;
	const auto *object = p_value.get_validated_object();
	return object && object->is_class(p_class);
}
} // namespace

void clear_inspect_properties() { classes.reset(); }

Array inspect_native_keys(const Variant &p_value) {
	Array keys;
	if (p_value.get_type() == Variant::DICTIONARY) return Dictionary(p_value).keys();
	if (p_value.get_type() == Variant::OBJECT) {
		auto *obj = p_value.get_validated_object();
		if (!obj) return keys;
		return native_properties(obj->get_class()).names;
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
	const auto properties = native_properties(klass).by_name;
	if (!properties.has(p_key)) return {};
	const Dictionary property = properties[p_key];
	const StringName key = property["name"];
	Variant value = db->class_get_property(p_object, key);
	InspectValue result{ nullptr, value, inspect_native_type(value), {} };
	if (!(static_cast<int64_t>(property["usage"]) & PROPERTY_USAGE_READ_ONLY) && !db->class_get_property_setter(klass, key).is_empty()) {
		result.write = [db, p_object, key, type = static_cast<Variant::Type>(static_cast<int64_t>(property["type"])), klass = StringName(property["class_name"])](const Variant &v) {
			return assignable(type, v) && (type != Variant::OBJECT || compatible_object(v, klass)) && db->class_set_property(p_object, key, v) == OK;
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
	const bool array = type == Variant::ARRAY, dictionary = type == Variant::DICTIONARY;
	if ((array && Array(holder).is_read_only()) || (dictionary && Dictionary(holder).is_read_only())) return result;
	if (p_parent.write || array || dictionary) {
		result.write = [holder, type, p_key, actual = value.get_type(), commit = p_parent.write](const Variant &v) mutable {
			auto declared = actual;
			StringName klass;
			if (type == Variant::ARRAY) {
				const Array arr = holder;
				declared = static_cast<Variant::Type>(arr.get_typed_builtin());
				klass = arr.get_typed_class_name();
			} else if (type == Variant::DICTIONARY) {
				const Dictionary dict = holder;
				declared = static_cast<Variant::Type>(dict.get_typed_value_builtin());
				klass = dict.get_typed_value_class_name();
			}
			if (!assignable(declared, v) || (declared == Variant::OBJECT && !compatible_object(v, klass))) return false;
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
