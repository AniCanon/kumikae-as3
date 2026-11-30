#include "lower_tasks.h"

namespace kas3::ir {

void Tasks::mark_child(Expr *p_expr) {
	if (!p_expr) return;
	if (p_expr->kind == NodeKind::Conditional) {
		const auto *test = static_cast<Conditional *>(p_expr);
		mark_child(test->then_value);
		mark_child(test->else_value);
	} else if (p_expr->kind == NodeKind::Binary) {
		auto *binary = static_cast<Binary *>(p_expr);
		if (binary->op == TokenKind::AmpAmp || binary->op == TokenKind::PipePipe) mark_child(binary->left);
		if (binary->op == TokenKind::AmpAmp || binary->op == TokenKind::PipePipe || binary->op == TokenKind::Comma) mark_child(binary->right);
	} else if (p_expr->kind == NodeKind::Call && p_expr->type && p_expr->type->kind == Type::Task) {
		const auto *call = static_cast<Call *>(p_expr);
		const Symbol *symbol = l_.callee_symbol(call->callee);
		const bool async = symbol && symbol->node && symbol->node->kind == NodeKind::FunctionDecl && static_cast<FunctionDecl *>(symbol->node)->is_async;
		const bool builtin = symbol && symbol->owner && symbol->owner->unit && symbol->owner->unit->is_builtin && symbol->owner->name == "Task";
		if (async || builtin) l_.scoped_calls_.insert(p_expr);
	}
}

void Tasks::scope(FunctionDecl *p_function) {
	walk(p_function->body, [&](Node *node) {
		if (node->kind == NodeKind::VarDecl) {
			for (auto &item : static_cast<VarDecl *>(node)->declarators) mark_child(item.initializer);
		} else if (node->kind == NodeKind::Await) {
			mark_child(static_cast<Await *>(node)->value);
		} else if (node->kind == NodeKind::Assign) {
			auto *assign = static_cast<Assign *>(node);
			const Symbol *target = l_.callee_symbol(assign->target);
			if (target && (target->kind == SymbolKind::Local || target->kind == SymbolKind::Parameter)) mark_child(assign->value);
		}
		return node->kind != NodeKind::FunctionExpr && node->kind != NodeKind::FunctionStmt;
	});
}

// Only source-level stores, argument passing, throws and returns escape. The subsequent frame transform
// emits its own spills and restores without visiting this path, so suspension keeps local tasks owned.
void Tasks::escapes(Op p_op, uint32_t p_at, uint32_t p_a, uint32_t p_b, uint32_t p_c) {
	const auto escape = [&](uint32_t reg) {
		if (!l_.fn().is_static && reg == 0) return; // The AS3 receiver cannot be a Task.
		const Kind kind = l_.kind_at(reg);
		if (kind == Kind::Obj || kind == Kind::Any) l_.fn().code.push_back({ Op::TaskEscape, reg, 0, 0, p_at });
	};
	if (op_shape(p_op)[2] == 'A') {
		for (uint32_t r : l_.fn().argument_lists[p_c]) escape(r);
	}
	switch (p_op) {
		case Op::SetField: case Op::HostSet: case Op::HostIndexSet: case Op::VecSet: case Op::DynSet: escape(p_c); break;
		case Op::SetGlobal: escape(p_b); break;
		case Op::Return: case Op::Throw: escape(p_a); break;
		default: break;
	}
}

} // namespace kas3::ir
