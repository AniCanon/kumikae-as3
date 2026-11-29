#include "../godot/worker_api.h"
#include "worker_effects.h"

#include "ast_walk.h"

namespace kas3 {
namespace {

Symbol *resolved(Expr *p_expr) {
	if (!p_expr) return nullptr;
	return p_expr->kind == NodeKind::Name ? static_cast<Name *>(p_expr)->symbol :
			p_expr->kind == NodeKind::Member ? static_cast<Member *>(p_expr)->resolved() : nullptr;
}

WorkerEdge edge(Expr *p_expr, Symbol *p_symbol, WorkerEdge::Use p_use) {
	auto *member = p_expr->kind == NodeKind::Member ? static_cast<Member *>(p_expr) : nullptr;
	const Type *receiver = member ? member->object->type : nullptr;
	return { p_symbol, p_use, !member || member->object->kind == NodeKind::ThisExpr,
		receiver && receiver->kind == Type::Instance ? receiver->symbol : nullptr,
		member && (member->object->kind == NodeKind::SuperExpr || member->object->kind == NodeKind::New),
		member && member->object->kind == NodeKind::SuperExpr };
}

bool node_type(const Symbol *p_type, const Symbol *p_node) {
	for (const Symbol *s = p_type; s && s->klass; s = s->klass->base) {
		if (s == p_node) return true;
	}
	return false;
}

} // namespace

WorkerSummary worker_summary(Compilation &p_compilation, Node *p_body) {
	WorkerSummary result;
	const Package *godot = p_compilation.find_package("godot");
	const auto *node = godot ? find_in(godot->definitions, "Node") : nullptr;
	std::unordered_map<Expr *, bool> writes; // True for a compound assignment, which also reads the getter.
	walk(p_body, [&](Node *part) {
		const auto report = [&](uint32_t offset, std::string what) {
			result.issues.push_back({ offset, "worker code cannot " + std::move(what) });
		};
		switch (part->kind) {
			case NodeKind::FunctionDecl: case NodeKind::FunctionExpr:
				return false; // Defining a function does not run its body.
			case NodeKind::Assign: {
				auto *assignment = static_cast<Assign *>(part);
				writes[assignment->target] = assignment->op != TokenKind::Assign;
			} break;
			case NodeKind::Postfix: writes[static_cast<Postfix *>(part)->operand] = true; break;
			case NodeKind::Unary: {
				auto *prefix = static_cast<Unary *>(part);
				if (prefix->op == TokenKind::PlusPlus || prefix->op == TokenKind::MinusMinus) writes[prefix->operand] = true;
			} break;
			case NodeKind::Call: {
				auto *callee = static_cast<Call *>(part)->callee;
				if (callee->kind == NodeKind::FunctionExpr) result.immediate.push_back(static_cast<FunctionExpr *>(callee)->function);
				if (auto *symbol = resolved(callee)) {
					if (symbol->kind == SymbolKind::Method || symbol->kind == SymbolKind::Function || symbol->kind == SymbolKind::LocalFunction) {
						result.edges.push_back(edge(callee, symbol, WorkerEdge::Call));
					}
				}
			} break;
			case NodeKind::New: {
				auto *make = static_cast<New *>(part);
				if (auto *klass = resolved(make->callee); klass && klass->kind == SymbolKind::Class) {
					if (node_type(klass, node)) report(part->offset, "construct a Godot Node");
					result.edges.push_back({ klass, WorkerEdge::Construct });
				}
			} break;
			case NodeKind::Name: case NodeKind::Member: {
				auto *expr = static_cast<Expr *>(part);
				auto *s = resolved(expr);
				if (!s || !s->unit) break;
				auto *member = part->kind == NodeKind::Member ? static_cast<Member *>(part) : nullptr;
				const uint32_t at = member ? member->name_offset : part->offset;
				if (!s->unit->is_declaration && !s->is_const &&
						(s->kind == SymbolKind::Variable || (s->kind == SymbolKind::Field && s->is_static()))) {
					report(at, "access mutable global " + quoted(p_compilation.qualified_name(s)));
				} else if (s->is_static() && !s->is_const && s->owner && s->owner->package == godot &&
						(has_tag(s->owner, "Singleton") || s->owner->name == "FileAccess" || s->owner->name == "DirAccess") &&
						!worker_api::allows(s->owner->name, s->name, false)) {
					report(at, "access Godot singleton " + quoted(s->owner->name));
				} else if (s->is_instance_member() && (node_type(s->owner, node) ||
						(member && member->object->type && member->object->type->kind == Type::Instance && node_type(member->object->type->symbol, node)))) {
					report(at, "access a scene object");
				}
				if (s->kind == SymbolKind::Property && !s->unit->is_declaration) {
					const auto write = writes.find(expr);
					if (write == writes.end() || write->second) result.edges.push_back(edge(expr, s, WorkerEdge::Get));
					if (write != writes.end()) result.edges.push_back(edge(expr, s, WorkerEdge::Set));
				}
			} break;
			default: break;
		}
		return true;
	});
	return result;
}

} // namespace kas3
