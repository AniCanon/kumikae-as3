#if !defined(__EMSCRIPTEN__) && (defined(KAS3_MOBILE_SOURCE_DEBUGGER) || (!defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(KAS3_RUNTIME_ONLY)))
#include "debug_inspect.h"
#include "debug_native_value.h"
#include "godot_host.h"
#include "godot_calls.h"
#include "fields.h"
#include "debug_capture.h"
#include "table.h"

#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cmath>

using namespace godot;
namespace kas3 {
namespace {
using Kind = ir::Kind;

std::string bytes(const String &p_text) {
	const auto chars = p_text.utf8();
	return { chars.get_data(), static_cast<size_t>(chars.length()) };
}

String kind_type(Kind p_kind) {
	switch (p_kind) {
		case Kind::I32: return "int";
		case Kind::U32: return "uint";
		case Kind::I64: return "Int64";
		case Kind::U8: return "byte";
		case Kind::F32: return "float";
		case Kind::F64: return "Number";
		case Kind::Bool: return "Boolean";
		case Kind::Str: return "String";
		default: return {};
	}
}

using Store = std::function<void(vm::Slot)>;

InspectValue slot(vm::Interpreter &p_vm, vm::Slot p_value, Kind p_kind, const Store &p_store = {}, const std::string &p_type = {}, uint32_t p_class = ir::NONE, bool p_starts_null = false) {
	InspectValue result;
	if (p_kind == Kind::Obj) result.object = static_cast<vm::Object *>(p_value.p);
	if (p_kind == Kind::Any && vm::any::tag(p_value) == vm::AnyTag::Object) result.object = static_cast<vm::Object *>(vm::any::pointer(p_value));
	if (result.object) {
		result.type = to_godot(p_vm.module().classes[result.object->klass].name);
	} else {
		result.native = to_variant(p_kind, p_value);
		result.type = kind_type(p_kind);
		if (p_kind == Kind::Any) {
			const auto tag = vm::any::tag(p_value);
			if (tag == vm::AnyTag::Undefined) result.type = "undefined";
			else if (tag == vm::AnyTag::Int) result.type = "int";
		}
		if (result.type.is_empty()) result.type = result.native.get_type() == Variant::NIL ? "null" : inspect_native_type(result.native);
	}
	if (p_store) {
		if (p_kind == Kind::Any) {
			result.write_undefined = [p_store, p_starts_null]() { p_store(p_starts_null ? vm::any::null() : vm::any::undefined()); return true; };
		}
		if (p_kind == Kind::Obj || p_kind == Kind::Any) {
			result.write_object = [&p_vm, p_class, p_kind, p_store](vm::Object *object) {
				if (p_kind == Kind::Obj && (p_class == ir::NONE || !vm::is_class(p_vm.module(), object, p_class))) return false;
				vm::Slot value{};
				if (p_kind == Kind::Any) value = vm::any::object(object);
				else value.p = object;
				p_store(value);
				return true;
			};
		}
		const String type = p_type.empty() && p_kind == Kind::Val ? result.type : to_godot(p_type);
		result.write = [p_store, &p_vm, p_kind, type](const Variant &v) {
			const auto actual = v.get_type();
			if (p_kind == Kind::Obj && actual != Variant::NIL) return false;
			if (p_kind != Kind::Obj && !arrives(p_kind, bytes(type), v)) return false;
			auto owned = from_variant(p_kind, v);
			if (!owned) return false;
			p_store(*owned);
			p_vm.discard(p_kind, *owned);
			return true;
		};
	}
	return result;
}

bool user_name(const std::string &p_name) { return !p_name.empty() && p_name.front() != '$'; }

std::optional<InspectValue> local(vm::Interpreter &p_vm, size_t p_frame, const std::string &p_name) {
	vm::Slot v{};
	Kind kind;
	if (!user_name(p_name) || !p_vm.local_at(p_frame, p_name, &v, &kind)) return {};
	Store store;
	const auto &fn = p_vm.function_at(p_frame);
	const auto *var = fn.local(p_name);
	if (const auto capture = vm::debug_capture(p_vm, p_frame, p_name, var != nullptr)) {
		const auto &member = p_vm.module().classes[capture->object->klass].fields[capture->field];
		if (!member.constant) store = [&p_vm, capture, kind](vm::Slot value) { p_vm.set_field(capture->object, capture->field, p_vm.heap().share(kind, value)); };
		return slot(p_vm, v, kind, store, member.engine_type, member.klass, member.starts_null);
	}
	if (!var) return {};
	if (p_name != "this" && var->access == ir::Local::Writable) {
		store = [&p_vm, p_frame, p_name, kind](vm::Slot value) { p_vm.set_local_at(p_frame, p_name, kind, value); };
	}
	return slot(p_vm, v, kind, store, var->reg < fn.engine_types.size() ? fn.engine_types[var->reg] : std::string(), var->klass, var->starts_null);
}

std::optional<InspectValue> element(vm::Interpreter &p_vm, vm::Vector *p_vector, const ir::Class &p_type, const Variant &p_key) {
	if (p_key.get_type() == Variant::STRING && String(p_key) == "length") return InspectValue{ nullptr, p_vector->length, "uint", {} };
	if (p_key.get_type() != Variant::INT) return {};
	const int64_t index = p_key;
	if (index < 0 || index >= p_vector->length) return {};
	const auto at = static_cast<uint32_t>(index);
	vm::Slot held = vm::place(p_vector, at);
	if (p_type.element_bare != ir::Bare::None) {
		std::string error;
		void *boxed = p_vm.heap().handles.boxed(p_type.element_bare, held, &error);
		if (!boxed) return {};
		held.p = boxed;
	}
	const auto &types = p_vm.module().engine_names;
	const auto &engine = p_type.element == Kind::Ref && p_type.element_check < types.size() ? types[p_type.element_check].name : p_type.element_type;
	auto value = slot(p_vm, held, p_type.element, [&p_vm, &p_type, p_vector, at](vm::Slot v) {
		if (p_type.element_bare != ir::Bare::None) {
			vm::Slot bare{};
			if (p_vm.heap().handles.unboxed(p_type.element_bare, v.p, &bare)) vm::set_place(p_vector, at, bare);
		} else if (p_vector->narrow) {
			vm::set_place(p_vector, at, v);
		} else {
			p_vm.heap().put(p_type.element, vm::slots_of(p_vector)[at], p_vm.heap().share(p_type.element, v));
		}
	}, engine, p_type.element_check, p_type.element_check == 0);
	if (p_type.element_bare != ir::Bare::None) {
		p_vm.discard(Kind::Val, held);
		value.write = [store = std::move(value.write)](const Variant &v) { return v.get_type() != Variant::NIL && store(v); };
	}
	return value;
}

std::optional<InspectValue> child(vm::Interpreter &p_vm, const InspectValue &p_parent, const Variant &p_key) {
	auto *obj = p_parent.object;
	if (!obj) return inspect_native_child(p_parent, p_key);
	const auto &type = p_vm.module().classes[obj->klass];
	if (type.element != Kind::Void) return element(p_vm, static_cast<vm::Vector *>(obj), type, p_key);
	if (p_key.get_type() == Variant::DICTIONARY && !type.native_base.empty()) return inspect_native_child(slot(p_vm, vm::owner_field(obj), Kind::Ref), p_key);
	if (p_key.get_type() != Variant::STRING) return {};
	const std::string key = bytes(p_key);
	if (type.table) {
		auto *table = vm::entries_of(obj);
		auto at = table->find_text(key);
		if (!at) return {};
		return slot(p_vm, table->value_at(*at), Kind::Any, [&p_vm, table, at](vm::Slot v) {
			p_vm.heap().put(Kind::Any, table->value_at(*at), p_vm.heap().share(Kind::Any, v));
		});
	}
	if (auto at = type.field(key); at && user_name(key)) {
		const auto &field = type.fields[*at];
		Store store;
		if (!field.constant) store = [&p_vm, obj, at, kind = field.kind](vm::Slot v) { p_vm.set_field(obj, *at, p_vm.heap().share(kind, v)); };
		return slot(p_vm, vm::field(type, obj, *at), field.kind, store, field.engine_type, field.klass, field.starts_null);
	}
	if (!type.native_base.empty()) return inspect_native_child(slot(p_vm, vm::owner_field(obj), Kind::Ref), p_key);
	return {};
}

Dictionary describe(vm::Interpreter &p_vm, const InspectValue &p_value, const Variant &p_key) {
	Dictionary result;
	if (p_key.get_type() == Variant::DICTIONARY) result["name"] = String(Dictionary(p_key).get("method", "")) + "()";
	else result["name"] = p_key.get_type() == Variant::INT ? "[" + p_key.stringify() + "]" : String(p_key);
	result["key"] = p_key;
	result["type"] = p_value.type;
	result["writable"] = static_cast<bool>(p_value.write);
	result["expandable"] = false;
	if (p_value.object) {
		const auto &klass = p_vm.module().classes[p_value.object->klass];
		result["expandable"] = true;
		result["value"] = "<" + p_value.type + ">";
		if (klass.element != Kind::Void) {
			int64_t length = static_cast<vm::Vector *>(p_value.object)->length;
			result["indexedVariables"] = length;
			result["value"] = p_value.type + String(" (") + String::num_int64(length) + ")";
		}
		return result;
	}
	const Variant &v = p_value.native;
	const auto type = v.get_type();
	if ((type >= Variant::VECTOR2 && type <= Variant::COLOR) || type == Variant::DICTIONARY || inspect_indexed(type)) result["valueEquality"] = true;
	if (type == Variant::OBJECT) {
		result["expandable"] = v.get_validated_object() != nullptr;
		result["value"] = "<" + p_value.type + ">";
	} else if (inspect_indexed(type) || type == Variant::DICTIONARY) {
		const int64_t count = inspect_size(v);
		result["value"] = p_value.type + String(" (") + String::num_int64(count) + ")";
		result["expandable"] = count != 0;
		result[type == Variant::DICTIONARY ? "namedVariables" : "indexedVariables"] = count;
	} else {
		result["expandable"] = !inspect_native_keys(v).is_empty();
		result["value"] = type == Variant::NIL ? (p_value.type == "undefined" ? "undefined" : "null") : v.stringify();
		if (type <= Variant::STRING && (type != Variant::FLOAT || std::isfinite(static_cast<double>(v)))) result["raw"] = v;
		if (type == Variant::STRING_NAME || type == Variant::NODE_PATH) result["raw"] = String(v);
	}
	return result;
}

Dictionary error(const String &p_error) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_error;
	return result;
}

class FrameInspection {
	vm::Interpreter &vm_;
	size_t frame_;
	InspectIdentities &ids_;
	const Array path_;
	const String root_;
	std::optional<InspectValue> cursor_;

	std::optional<InspectValue> member(const Variant &p_key) {
		const auto self = local(vm_, frame_, "this");
		return self ? child(vm_, *self, p_key) : std::nullopt;
	}

	bool preview_key(const Variant &p_key) const {
		return cursor_ && cursor_->native.get_type() == Variant::DICTIONARY && p_key.get_type() != Variant::STRING && p_key.get_type() != Variant::INT;
	}

	Dictionary dictionary_preview(const Variant &p_key) {
		// A native dictionary can use any Variant as a key. Keep non-addressable keys inside the game.
		const Variant v = Dictionary(cursor_->native)[p_key];
		const String label = Variant::get_type_name(p_key.get_type());
		auto item = describe(vm_, InspectValue{ nullptr, v, inspect_native_type(v), {} }, label);
		if (p_key.get_type() <= Variant::COLOR) item["name"] = p_key.stringify();
		item.erase("key");
		item["unsupportedKey"] = label;
		item["expandable"] = false;
		return item;
	}

	std::optional<InspectValue> resolve(const Variant &p_key) {
		if (preview_key(p_key)) return {};
		if (cursor_) return child(vm_, *cursor_, p_key);
		if (p_key.get_type() == Variant::DICTIONARY && root_ != "locals") return member(p_key);
		if (p_key.get_type() != Variant::STRING) return {};
		if (root_ != "members") {
			auto value = local(vm_, frame_, bytes(p_key));
			if (value || root_ == "locals") return value;
		}
		return member(p_key);
	}

	Array keys() {
		Array names;
		if (!cursor_) {
			for (const auto &var : vm_.function_at(frame_).locals) if (user_name(var.name)) names.push_back(to_godot(var.name));
			for (const auto &name : vm::debug_capture_names(vm_, frame_)) if (!names.has(to_godot(name))) names.push_back(to_godot(name));
			return names;
		}
		if (!cursor_->object) return inspect_native_keys(cursor_->native);
		auto *obj = cursor_->object;
		const auto &klass = vm_.module().classes[obj->klass];
		if (klass.table) {
			for (const auto &entry : vm::entries_of(obj)->all()) {
				if (vm::any::tag(entry.key) == vm::AnyTag::String) names.push_back(to_variant(Kind::Any, entry.key));
			}
		} else {
			for (const auto &field : klass.fields) if (user_name(field.name)) names.push_back(to_godot(field.name));
			if (!klass.native_base.empty() && root_ != "members") {
				const auto properties = inspect_native_keys(to_variant(Kind::Ref, vm::owner_field(obj)));
				for (int64_t i = 0; i < properties.size(); ++i) if (!names.has(properties[i])) names.push_back(properties[i]);
			}
		}
		return names;
	}

	Dictionary list(const Dictionary &p_req) {
		if (path_.size() == 1 && root_ == "members") cursor_ = local(vm_, frame_, "this");
		const auto *obj = cursor_ ? cursor_->object : nullptr;
		const bool indexed = obj ? vm_.module().classes[obj->klass].element != Kind::Void : cursor_ && inspect_indexed(cursor_->native.get_type());
		Array result, names;
		int64_t total = 0;
		const String filter = p_req.get("filter", "");
		if (filter != (indexed ? "named" : "indexed") && (root_ != "members" || cursor_)) {
			if (indexed) total = obj ? static_cast<vm::Vector *>(cursor_->object)->length : inspect_size(cursor_->native);
			else {
				names = keys();
				total = names.size();
			}
			const int64_t start = std::clamp<int64_t>(p_req.get("start", 0), 0, total);
			const int64_t count = std::clamp<int64_t>(p_req.get("count", 100), 1, 512);
			for (int64_t i = start; i < start + std::min(total - start, count); ++i) {
				const Variant key = indexed ? Variant(i) : Variant(names[i]);
				if (preview_key(key)) result.push_back(dictionary_preview(key));
				else if (const auto item = resolve(key)) result.push_back(describe(vm_, *item, key));
			}
		}
		Dictionary response;
		response["ok"] = true;
		response["variables"] = result;
		response["total"] = total;
		return response;
	}

	bool replace(const Variant &p_wire) {
		if (p_wire.get_type() == Variant::DICTIONARY && Dictionary(p_wire).has("path")) {
			const Variant source = Dictionary(p_wire)["path"];
			if (source.get_type() != Variant::ARRAY) return false;
			FrameInspection rhs(vm_, frame_, ids_, source);
			if (!rhs.follow().is_empty() || !rhs.cursor_) return false;
			if (rhs.cursor_->type == "undefined") return cursor_->write_undefined && cursor_->write_undefined();
			return rhs.cursor_->object ? cursor_->write_object && cursor_->write_object(rhs.cursor_->object) : cursor_->write(rhs.cursor_->native);
		}
		if (p_wire.get_type() == Variant::DICTIONARY && Dictionary(p_wire).get("undefined", false) == Variant(true)) {
			return cursor_->write_undefined && cursor_->write_undefined();
		}
		const auto value = inspect_input(p_wire);
		return value && cursor_->write(*value);
	}

public:
	FrameInspection(vm::Interpreter &p_vm, size_t p_frame, InspectIdentities &p_ids, const Array &p_path) :
			vm_(p_vm), frame_(p_frame), ids_(p_ids), path_(p_path), root_(p_path.is_empty() ? String() : String(p_path[0])) {}

	Dictionary follow() {
		if (path_.is_empty() || path_.size() > 64 || (root_ != "auto" && root_ != "locals" && root_ != "members")) return error("Invalid AS3 variable path.");
		for (int64_t i = 1; i < path_.size(); ++i) {
			cursor_ = resolve(path_[i]);
			if (!cursor_) {
				if (path_[i].get_type() == Variant::DICTIONARY) return error("Unavailable native inspection query or invalid arguments: " + String(Dictionary(path_[i]).get("method", "")));
				return error("Unknown AS3 variable or property: " + path_[i].stringify());
			}
		}
		return {};
	}

	Dictionary request(const Dictionary &p_req) {
		const Dictionary failure = follow();
		if (!failure.is_empty()) return failure;
		const String op = p_req.get("op", "");
		if (op == "list") return list(p_req);
		if (!cursor_ || (op != "read" && op != "write")) return error("Invalid AS3 inspection request.");
		if (op == "write") {
			if (!cursor_->write) return error("This value is read-only.");
			if (!p_req.has("value")) return error("Missing replacement value.");
			if (!replace(p_req["value"])) return error("The replacement does not fit " + cursor_->type + ".");
			Dictionary read = p_req.duplicate();
			read["op"] = "read";
			return FrameInspection(vm_, frame_, ids_, path_).request(read);
		}
		Dictionary response;
		response["ok"] = true;
		auto value = describe(vm_, *cursor_, path_[path_.size() - 1]);
		const auto identity = ids_.identity(cursor_->object, cursor_->native);
		if (!identity.is_empty()) value["identity"] = identity;
		response["variable"] = value;
		return response;
	}
};
} // namespace

InspectIdentities::~InspectIdentities() {
	for (const auto &entry : objects_) vm_.release_object(entry.first);
}

String InspectIdentities::identity(vm::Object *p_object, const Variant &p_value) {
	if (p_object) {
		const auto entry = objects_.emplace(p_object, objects_.size() + 1);
		if (entry.second) vm::retain(p_object);
		return String("as3:") + String::num_uint64(entry.first->second);
	}
	if (p_value.get_type() == Variant::OBJECT) {
		if (auto *native = p_value.get_validated_object()) return String("godot:") + String::num_uint64(native->get_instance_id());
	} else if (p_value.get_type() == Variant::ARRAY || p_value.get_type() == Variant::DICTIONARY) {
		for (size_t i = 0; i < containers_.size(); ++i) {
			if (UtilityFunctions::is_same(containers_[i], p_value)) return String("container:") + String::num_uint64(i + 1);
		}
		containers_.push_back(p_value);
		return String("container:") + String::num_uint64(containers_.size());
	}
	return {};
}

Dictionary inspect_values(vm::Interpreter &p_vm, size_t p_frame, InspectIdentities &p_ids, const Dictionary &p_request) {
	if (Variant(p_request.get("path", Variant())).get_type() != Variant::ARRAY) return error("Missing variable path.");
	return FrameInspection(p_vm, p_frame, p_ids, p_request["path"]).request(p_request);
}
} // namespace kas3
#endif
