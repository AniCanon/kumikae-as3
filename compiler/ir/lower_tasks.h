// Task classes and the await expression shared by interpreted and generated async functions.
#pragma once

#include "lowerer.h"

namespace kas3 {
namespace ir {

class Tasks {
	Lowerer &l_;
	void mark_child(Expr *p_expr);

public:
	explicit Tasks(Lowerer &p_lowerer) : l_(p_lowerer) {}
	void scope(FunctionDecl *p_function);
	void escapes(Op p_op, uint32_t p_at, uint32_t p_a, uint32_t p_b, uint32_t p_c);
	uint32_t base(const Type *p_task);
	std::optional<uint32_t> call(Call *p_call);
	uint32_t wait(uint32_t p_child, const Type *p_result, uint32_t p_position);
	uint32_t await(Expr *p_operand, const Type *p_result, uint32_t p_position);
	void prepare_ready(Unit &p_unit);
	void finish(FunctionDecl *p_decl);
};

} // namespace ir
} // namespace kas3
