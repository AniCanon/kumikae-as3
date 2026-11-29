#include "lower_tasks.h"
#include "lower_calls.h"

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

bool Tasks::can_start(FunctionDecl *p_decl, Symbol *p_symbol) const {
	if (!p_decl->is_async || p_decl->is_generator || !p_decl->body || !p_decl->return_type) return false;
	Kind result;
	for (const auto &param : p_decl->parameters) {
		if (param.is_rest || param.default_value) return false;
	}
	const Type *type = l_.compilation_.type_of(p_decl->return_type);
	if (!l_.kind_of(type, &result) || result == Kind::Any || type->kind == Type::Task || is_engine(result)) return false;
	// A Godot owner can be freed reentrantly during the first resume. Register its Task first.
	for (Symbol *owner = p_symbol->is_instance_member() ? p_symbol->owner : nullptr; owner && owner->klass; owner = owner->klass->base) {
		if (l_.is_godot(owner)) return false;
	}
	// The factory captures the call's supplied argument count before running default expressions.
	bool safe = true;
	walk(p_decl->body, [&](Node *node) {
		if (node->kind == NodeKind::Name) {
			const Symbol *name = static_cast<Name *>(node)->symbol;
			if (name && !name->unit) safe = false; // The implicit arguments array.
		}
		return safe && node->kind != NodeKind::FunctionExpr && node->kind != NodeKind::FunctionStmt;
	});
	return safe;
}

bool Tasks::is_statically_bound(const Call *p_call, const Symbol *p_symbol) {
	if (p_symbol->kind != SymbolKind::Method || p_symbol->is_static() ||
			(p_symbol->modifiers & (Modifiers::Private | Modifiers::Final)) ||
			(p_symbol->owner && (p_symbol->owner->modifiers & Modifiers::Final))) return true;
	return p_call->callee->kind == NodeKind::Member && static_cast<Member *>(p_call->callee)->object->kind == NodeKind::SuperExpr;
}

void Tasks::prepare_ready(Unit &p_unit) {
	walk(p_unit.tree, [&](Node *node) {
		if (node->kind == NodeKind::FunctionDecl && static_cast<FunctionDecl *>(node)->is_async) l_.has_async_functions_ = true;
		if (node->kind != NodeKind::Await) return;
		Expr *operand = static_cast<Await *>(node)->value;
		if (!operand || operand->kind != NodeKind::Call) return;
		auto *call = static_cast<Call *>(operand);
		Symbol *symbol = l_.callee_symbol(call->callee);
		if (!symbol || !symbol->node || symbol->node->kind != NodeKind::FunctionDecl) return;
		if (!is_statically_bound(call, symbol)) return;
		auto *decl = static_cast<FunctionDecl *>(symbol->node);
		if (!l_.functions_.count(decl) || l_.ready_bodies_.count(decl) || l_.start_bodies_.count(decl)) return;
		const bool leaf = scalar_leaf(decl, l_.compilation_);
		if (!leaf && !can_start(decl, symbol)) return;
		auto &bodies = leaf ? l_.ready_bodies_ : l_.start_bodies_;
		bodies[decl] = static_cast<uint32_t>(l_.module_.functions.size());
		l_.module_.functions.emplace_back();
	});
}

void Tasks::check_cancel(uint32_t p_marker, uint32_t p_position) {
	// The frame transform patches this load to the current task's cancellation flag.
	const uint32_t flag = l_.reg(Kind::I64);
	const uint32_t cancel = l_.reg(Kind::Bool);
	l_.emit(Op::GetField, p_position, flag, p_marker, NONE);
	l_.emit(Op::I64ToBool, p_position, cancel, flag);
	const uint32_t ready = l_.emit(Op::JumpIfNot, p_position, cancel);
	l_.emit(Op::TaskRead, p_position, NONE, p_marker, NONE);
	l_.patch(ready, l_.here());
}

uint32_t Tasks::await_start(Call *p_call, Symbol *p_symbol, uint32_t p_start, const Type *p_result, uint32_t p_position) {
	const uint32_t value = Calls(l_).script_call(p_call, p_symbol, p_start, l_.compilation_.any_type());
	const uint32_t task = base(l_.compilation_.task_type(p_result));
	const uint32_t promoted = l_.reg(Kind::Bool);
	l_.emit(Op::AnyIs, p_position, promoted, value, task);
	const uint32_t immediate = l_.emit(Op::JumpIfNot, p_position, promoted);
	const uint32_t child = l_.reg(Kind::Obj);
	l_.emit(Op::FromAny, p_position, child, value, task);
	const bool scoped = l_.result_type_->kind != Type::Stream;
	if (!scoped) l_.emit(Op::TaskChild, p_position, child, child);
	const uint32_t result = wait(child, p_result, p_position, scoped);
	const uint32_t done = l_.emit(Op::Jump, p_position);
	l_.patch(immediate, l_.here());
	check_cancel(value, p_position);
	if (p_result->kind != Type::Void) l_.emit(Op::FromAny, p_position, result, value, NONE);
	l_.patch(done, l_.here());
	return result;
}

} // namespace kas3::ir
