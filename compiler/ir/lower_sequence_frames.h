// Rewrites a lowered generator into a factory and a typed script frame, using instructions shared by both backends.
#pragma once

#include "ir.h"

namespace kas3 {
namespace ir {

void make_sequence_frame(Module &p_module, uint32_t p_factory, uint32_t p_base,
		const std::vector<std::pair<uint32_t, uint32_t>> &p_yields, std::string_view p_source, bool p_debug);

void make_stream_frame(Module &p_module, uint32_t p_factory, uint32_t p_base,
		const std::vector<std::pair<uint32_t, uint32_t>> &p_yields, const std::vector<std::pair<uint32_t, uint32_t>> &p_awaits,
		std::string_view p_source, uint32_t p_pull_task, uint32_t p_close_task, bool p_debug);

} // namespace ir
} // namespace kas3
