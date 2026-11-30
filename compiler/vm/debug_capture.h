#pragma once

#include "interpreter.h"

namespace kas3::vm {
struct CapturedLocal {
	Object *object;
	uint32_t field;
};
std::optional<CapturedLocal> debug_capture(const Interpreter &p_vm, size_t p_frame, std::string_view p_name, bool p_declared);
std::vector<std::string> debug_capture_names(const Interpreter &p_vm, size_t p_frame);
} // namespace kas3::vm
