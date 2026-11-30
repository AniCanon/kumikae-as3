// A counted worker loop that initializes only its own numeric vector from the index or a repeated scalar.
#pragma once

#include "adjacent_uses.h"
#include "runtime.h"

namespace kas3::vm {

struct IndexFill {
	ir::Kind kind = ir::Kind::Void;
	uint32_t scalar = ir::NONE; // NONE writes the index.

	static std::optional<IndexFill> match(const ir::Function &p_function, const ir::AdjacentUses &p_uses,
			uint32_t p_head, uint32_t p_increment, uint32_t p_index);
	uint32_t advance(const ir::Module &p_module, Slot *r_values, uint32_t p_vector, uint32_t p_index,
			uint32_t p_head, uint32_t &r_countdown) const;
};

} // namespace kas3::vm
