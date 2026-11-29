#include "lower_tasks.h"

namespace kas3::ir {

// A directly awaited scalar expression can run as an ordinary typed function. Restrict this to
// non-throwing arithmetic so exceptions and cancellation keep their ordering at the await site.
static bool scalar_leaf(FunctionDecl *p_decl, Compilation &p_compilation) {
	if (!p_decl->is_async || !p_decl->body || p_decl->body->statements.count != 1 ||
			p_decl->body->statements[0]->kind != NodeKind::Return || !p_decl->return_type) return false;
	auto numeric = [](const Type *type) {
		if (!type || !type->symbol || !type->symbol->unit || !type->symbol->unit->is_builtin) return false;
		const auto name = type->symbol->name;
		return name == "int" || name == "uint" || name == "float" || name == "Number" || name == "Boolean" || name == "byte";
	};
	if (!numeric(p_compilation.type_of(p_decl->return_type))) return false;
	for (const auto &param : p_decl->parameters) {
		if (!param.type || !numeric(p_compilation.type_of(param.type)) || param.is_rest || param.default_value) return false;
	}
	auto *expr = static_cast<Return *>(p_decl->body->statements[0])->value;
	if (!expr) return false;
	bool safe = true;
	walk(expr, [&](Node *node) {
		switch (node->kind) {
			case NodeKind::NumberLit: case NodeKind::BoolLit: break;
			case NodeKind::Name: {
				const auto *symbol = static_cast<Name *>(node)->symbol;
				safe = safe && symbol && symbol->kind == SymbolKind::Parameter;
				break;
			}
			case NodeKind::Binary: {
				const auto op = static_cast<Binary *>(node)->op;
				safe = safe && (op == TokenKind::Plus || op == TokenKind::Minus || op == TokenKind::Star);
				break;
			}
			default: safe = false;
		}
		return safe;
	});
	return safe;
}

void Tasks::prepare_ready(Unit &p_unit) {
	walk(p_unit.tree, [&](Node *node) {
		if (node->kind != NodeKind::Await) return;
		Expr *operand = static_cast<Await *>(node)->value;
		if (!operand || operand->kind != NodeKind::Call) return;
		auto *call = static_cast<Call *>(operand);
		Symbol *symbol = l_.callee_symbol(call->callee);
		if (!symbol || !symbol->node || symbol->node->kind != NodeKind::FunctionDecl) return;
		if (symbol->kind == SymbolKind::Method && !symbol->is_static() && !(symbol->modifiers & Modifiers::Private)) return;
		auto *decl = static_cast<FunctionDecl *>(symbol->node);
		if (!l_.functions_.count(decl) || l_.ready_bodies_.count(decl) || !scalar_leaf(decl, l_.compilation_)) return;
		l_.ready_bodies_[decl] = static_cast<uint32_t>(l_.module_.functions.size());
		l_.module_.functions.emplace_back();
	});
}

} // namespace kas3::ir
