// Splits an async function at its awaits. The ordinary call allocates its Task and runs its first resume.
#pragma once

#include "ir.h"

namespace kas3 {
namespace ir {

void make_task_frame(Module &p_module, uint32_t p_function, uint32_t p_base,
		const std::vector<std::pair<uint32_t, uint32_t>> &p_awaits, std::string_view p_source, uint32_t p_start = NONE, bool p_scalar_leaf = false);

} // namespace ir
} // namespace kas3
