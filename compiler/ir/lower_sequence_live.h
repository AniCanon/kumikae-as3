// Source registers whose values the factory or a suspension must put on the frame.
#pragma once

#include "ir.h"

namespace kas3 {
namespace ir {

struct SequenceSpills {
	std::vector<uint32_t> initial;
	std::vector<std::vector<uint32_t>> yields;
	std::vector<std::vector<uint32_t>> entries;
	std::vector<uint32_t> field; // Per source register, NONE if it never needs a frame field.
};

SequenceSpills sequence_spills(const Function &p_source, const std::vector<std::pair<uint32_t, uint32_t>> &p_yields,
		uint32_t p_first_field, const std::vector<std::pair<uint32_t, uint32_t>> &p_inner_awaits = {},
		const std::vector<uint32_t> &p_entries = {}, bool p_capture_initial = true, bool p_debug = false);

} // namespace ir
} // namespace kas3
