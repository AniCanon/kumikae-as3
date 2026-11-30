// A parallel body can only reach the numeric element at its own index and explicitly shared atomic cells.
#include "typer.h"
#include "ast_walk.h"

namespace kas3 {

void Typer::check_parallel(Call *p_call) {
	if (p_call->arguments.count != 2) return;
	const bool asynchronous = static_cast<Member *>(p_call->callee)->name == "eachAsync";
	const std::string name = asynchronous ? "Parallel.eachAsync" : "Parallel.each";
	Expr *body = p_call->arguments[1];
	if (body->kind != NodeKind::FunctionExpr) {
		error(body->offset, name + " requires an inline function(index:int):void");
		return;
	}
	const auto *function = static_cast<FunctionExpr *>(body)->function;
	if (function->is_async || function->parameters.count != 1 || compilation_.type_of(function->parameters[0].type) != int_ ||
			compilation_.type_of(function->return_type)->kind != Type::Void) {
		error(body->offset, name + " requires an inline function(index:int):void");
		return;
	}
	const auto *index_symbol = function->parameters[0].symbol;
	std::unordered_set<const Node *> permitted;
	const auto own_local = [&](Expr *expr) {
		if (expr->kind != NodeKind::Name) return false;
		const auto *s = static_cast<Name *>(expr)->symbol;
		return s && s->kind == SymbolKind::Local && s->offset > function->body->offset && s->offset < function->body->end;
	};
	const auto safe_write = [&](Expr *target) { return target->kind == NodeKind::Index || own_local(target); };
	bool reported = false;
	walk(function->body, [&](Node *node) {
		if (reported || permitted.count(node)) return false;
		bool ok = true;
		switch (node->kind) {
			case NodeKind::Block: case NodeKind::ExprStmt: case NodeKind::Empty: case NodeKind::VarStmt:
			case NodeKind::VarDecl: case NodeKind::TypeRef: case NodeKind::If: case NodeKind::Binary:
			case NodeKind::Conditional: case NodeKind::NumberLit: case NodeKind::BoolLit:
				break;
			case NodeKind::Name: {
				const auto *name = static_cast<Name *>(node);
				ok = name->symbol && (name->symbol->kind == SymbolKind::Local || name->symbol->kind == SymbolKind::Parameter) &&
						(numeric(name->type) || name->type == boolean_);
				break;
			}
			case NodeKind::Index: {
				auto *index = static_cast<Index *>(node);
				const Type *type = index->object->type;
				ok = index->object->kind == NodeKind::Name && type && type->kind == Type::Vector && numeric(type->element) &&
						index->index->kind == NodeKind::Name && static_cast<Name *>(index->index)->symbol == index_symbol;
				if (ok) {
					const auto *s = static_cast<Name *>(index->object)->symbol;
					ok = s && (s->kind == SymbolKind::Local || s->kind == SymbolKind::Parameter);
					permitted.insert(index->object);
				}
				break;
			}
			case NodeKind::Call: {
				auto *call = static_cast<Call *>(node);
				if (call->callee->kind == NodeKind::Member) {
					auto *member = static_cast<Member *>(call->callee);
					const Symbol *method = member->resolved();
					const auto *receiver = member->object->kind == NodeKind::Name ? static_cast<Name *>(member->object)->symbol : nullptr;
					if (asynchronous && method && method->owner && method->owner->name == "AtomicInt") {
						reported = true;
						error(node->offset, "Parallel.eachAsync requires numeric snapshots and cannot update or read an AtomicInt");
						return false;
					}
					ok = method && method->owner && method->owner->unit->is_builtin && method->owner->name == "AtomicInt" &&
							receiver && (receiver->kind == SymbolKind::Local || receiver->kind == SymbolKind::Parameter);
				} else {
					const auto *name = call->callee->kind == NodeKind::Name ? static_cast<Name *>(call->callee)->symbol : nullptr;
					ok = name && name->kind == SymbolKind::Class && name->unit->is_builtin && numeric(call->type);
				}
				if (ok) permitted.insert(call->callee);
				break;
			}
			case NodeKind::Assign: ok = safe_write(static_cast<Assign *>(node)->target); break;
			case NodeKind::Postfix: ok = safe_write(static_cast<Postfix *>(node)->operand); break;
			case NodeKind::Unary: {
				const auto *unary = static_cast<Unary *>(node);
				ok = unary->op != TokenKind::KwDelete && ((unary->op != TokenKind::PlusPlus && unary->op != TokenKind::MinusMinus) || safe_write(unary->operand));
				break;
			}
			default: ok = false; break;
		}
		if (!ok) {
			reported = true;
			error(node->offset, "a parallel body can only update its own numeric vector index, local scalars or an AtomicInt");
		}
		return ok;
	});
}

} // namespace kas3
