#pragma once

#include "interpreter.h"
#include <godot_cpp/variant/dictionary.hpp>

namespace kas3 {
// Handles are source paths resolved against the current stop, never addresses supplied by a client.
godot::Dictionary inspect_values(vm::Interpreter &p_vm, size_t p_frame, const godot::Dictionary &p_request);
void begin_inspection();
void end_inspection();
} // namespace kas3
