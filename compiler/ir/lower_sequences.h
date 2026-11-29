// The typed protocol of a synchronous sequence, and the frame its generator suspends in.
#pragma once

#include "lowerer.h"

namespace kas3 {
namespace ir {

class Sequences {
	Lowerer &l_;
	std::string element_name(const Type *p_type);

public:
	explicit Sequences(Lowerer &p_lowerer) : l_(p_lowerer) {}
	static constexpr uint32_t CURRENT = 0; // Typed field inherited by every producer of the same element.
	static constexpr uint32_t ADVANCE = 0;
	static constexpr uint32_t CLOSE = 1;
	uint32_t base(const Type *p_sequence);
	void yield_value(Yield *p_yield);
	void finish(FunctionDecl *p_decl);
};

} // namespace ir
} // namespace kas3
