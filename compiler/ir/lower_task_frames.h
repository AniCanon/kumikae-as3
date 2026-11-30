// Splits an async function at its awaits. The ordinary call allocates its Task and runs its first resume.
#pragma once

#include "ir.h"

namespace kas3 {
namespace ir {

// True when every successful path must own a frame before returning.
bool make_task_frame(Module &p_module, uint32_t p_function, uint32_t p_base,
		const std::vector<std::pair<uint32_t, uint32_t>> &p_awaits, std::string_view p_source, uint32_t p_start = NONE, bool p_debug = false);

} // namespace ir
} // namespace kas3
