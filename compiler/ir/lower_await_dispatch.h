// Which implementation a directly awaited call runs, using the dispatch tables of this module.
#pragma once

#include "lowerer.h"

namespace kas3::ir {

class AwaitDispatch {
	enum class Body { Factory, Scalar, Start };
	Lowerer &l_;
	std::vector<Symbol *> methods_;
	std::unordered_map<const FunctionDecl *, Body> kinds_;
	std::unordered_map<const FunctionDecl *, std::unordered_map<uint32_t, AwaitEntry>> families_;
	std::unordered_map<const Symbol *, const Symbol *> locals_;
	std::unordered_set<const Unit *> scanned_;

	const Symbol *constructed(Expr *p_expr) const;
	void index_locals(Unit &p_unit);
	FunctionDecl *method(const FunctionDecl *p_decl, uint32_t p_class);
	AwaitEntry family(FunctionDecl *p_decl, uint32_t p_receiver);
	Body kind(FunctionDecl *p_decl);
	AwaitEntry direct(FunctionDecl *p_decl);
	uint32_t body(std::unordered_map<const FunctionDecl *, uint32_t> &r_bodies, FunctionDecl *p_decl);

public:
	explicit AwaitDispatch(Lowerer &p_lowerer) : l_(p_lowerer) {}
	AwaitEntry target(Call *p_call, Symbol *p_symbol);
};

} // namespace kas3::ir
