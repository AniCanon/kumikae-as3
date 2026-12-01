#pragma once

#include "interpreter.h"
#include <godot_cpp/variant/variant.hpp>
#include <unordered_map>

namespace kas3 {
// A stop retains only the AS3 objects actually compared by watches. The parked thread owns this
// table and releases its references before its VM can resume or be destroyed.
class InspectIdentities {
	vm::Interpreter &vm_;
	std::unordered_map<vm::Object *, size_t> objects_;
	std::vector<godot::Variant> containers_;

public:
	explicit InspectIdentities(vm::Interpreter &p_vm) : vm_(p_vm) {}
	InspectIdentities(const InspectIdentities &) = delete;
	~InspectIdentities();
	godot::String identity(vm::Object *p_object, const godot::Variant &p_value);
};

// Handles are source paths resolved against the current stop, never addresses supplied by a client.
godot::Dictionary inspect_values(vm::Interpreter &p_vm, size_t p_frame, InspectIdentities &p_ids, const godot::Dictionary &p_request);
void begin_inspection();
void end_inspection();
} // namespace kas3
