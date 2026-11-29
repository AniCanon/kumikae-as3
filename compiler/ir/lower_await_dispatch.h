// Which implementation a directly awaited call runs, using the dispatch tables of this module.
#pragma once

#include "lowerer.h"

namespace kas3::ir {

class AwaitDispatch {
	Lowerer &l_;
	std::vector<Symbol *> methods_;
	std::unordered_map<const FunctionDecl *, std::unordered_map<uint32_t, FunctionDecl *>> families_;
	std::unordered_map<const Symbol *, const Symbol *> locals_;
	std::unordered_set<const Unit *> scanned_;

	const Symbol *constructed(Expr *p_expr) const;
	void index_locals(Unit &p_unit);
	FunctionDecl *implementation(const FunctionDecl *p_decl, uint32_t p_receiver, bool p_exact);

public:
	explicit AwaitDispatch(Lowerer &p_lowerer) : l_(p_lowerer) {}
	FunctionDecl *target(Call *p_call, Symbol *p_symbol);
};

} // namespace kas3::ir
