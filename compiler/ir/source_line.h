// AS3 line numbers are one-based. A stripped module may omit a file's line table.
#pragma once

#include "ir_module.h"

#include <algorithm>

namespace kas3::ir {

inline uint32_t source_line(const Module &p_module, uint32_t p_file, uint32_t p_position) {
	if (p_file >= p_module.lines.size()) return 0;
	const auto &lines = p_module.lines[p_file];
	return static_cast<uint32_t>(std::upper_bound(lines.begin(), lines.end(), p_position) - lines.begin());
}

} // namespace kas3::ir
