// Adds the async advance and close methods to a stream. Each pull is a Task that can wait independently.
#pragma once

#include "ir.h"

namespace kas3 {
namespace ir {

void stream_entries(Module &p_module, uint32_t p_stream, uint32_t p_step, uint32_t p_pull_task, uint32_t p_close_task,
		const std::vector<std::pair<uint32_t, uint32_t>> &p_awaits, bool p_debug);

} // namespace ir
} // namespace kas3
