// Task classes and the await expression shared by interpreted and generated async functions.
#pragma once

#include "lowerer.h"

namespace kas3 {
namespace ir {

class Tasks {
	friend class AwaitDispatch;
	Lowerer &l_;
	void mark_child(Expr *p_expr);
	void check_cancel(uint32_t p_marker, uint32_t p_position);
	uint32_t await_start(Call *p_call, Symbol *p_symbol, uint32_t p_start, const Type *p_result, uint32_t p_position, Op p_dispatch);
	bool scalar_leaf(FunctionDecl *p_decl) const;
	bool can_start(FunctionDecl *p_decl) const;
	void prepare_ready(Unit &p_unit, class AwaitDispatch &p_dispatch);

public:
	explicit Tasks(Lowerer &p_lowerer) : l_(p_lowerer) {}
	void scope(FunctionDecl *p_function);
	void escapes(Op p_op, uint32_t p_at, uint32_t p_a, uint32_t p_b, uint32_t p_c);
	uint32_t base(const Type *p_task);
	std::optional<uint32_t> call(Call *p_call);
	uint32_t wait(uint32_t p_child, const Type *p_result, uint32_t p_position, bool p_scoped = false);
	uint32_t await(Expr *p_operand, const Type *p_result, uint32_t p_position);
	void prepare_ready(const std::vector<Unit *> &p_units);
	void finish(FunctionDecl *p_decl);
	void bind_eager_calls();
};

} // namespace ir
} // namespace kas3
