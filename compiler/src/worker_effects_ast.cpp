#include "../godot/worker_api.h"
#include "worker_effects.h"

#include "ast_walk.h"
#include "builtins.h"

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

bool unavailable_member(const Symbol &p_member, const Member *p_access, const Symbol *p_object, const Package *p_godot) {
	if (!p_access || !p_member.owner || p_member.owner->package != p_godot || p_member.is_const) return false;
	if (p_member.is_static()) {
		return (worker_api::resource(p_member.owner->name) || worker_api::value(p_member.owner->name)) &&
				!(p_member.owner->name == "Image" && p_member.name == "createEmpty");
	}
	const auto *type = p_access->object->type;
	if (!p_member.is_instance_member() || !type || type->kind != Type::Instance || type->symbol->package != p_godot) return false;
	const auto &receiver = type->symbol->name;
	if (!node_type(type->symbol, p_object) && !worker_api::value(receiver)) return false;
	const auto name = godot_name(p_member.owner->name, p_member.name);
	return !name || !(worker_api::component(receiver, *name) || worker_api::instance_method(receiver, *name));
}

const Symbol *engine_value(const Expr *p_expr, const Package *p_package) {
	const auto *type = p_expr ? p_expr->type : nullptr;
	auto *s = type && type->kind == Type::Instance ? type->symbol : nullptr;
	return s && s->package == p_package && worker_api::value(s->name) ? s : nullptr;
}

bool shared_constant(Compilation &p_compilation, Symbol &p_symbol) {
	const auto *type = p_compilation.type_of(p_symbol.type);
	// Only value slots and immutable strings can be copied by the isolated VM.
	if (type->kind == Type::Instance && type->symbol && type->symbol->unit->is_builtin) {
		for (auto scalar : { "int", "uint", "Int64", "Number", "Boolean", "byte", "float", "String" }) {
			if (type->symbol == p_compilation.builtin(scalar)) return false;
		}
	}
	return true;
}

} // namespace

WorkerSummary worker_summary(Compilation &p_compilation, Node *p_body) {
	WorkerSummary result;
	const Package *godot = p_compilation.find_package("godot");
	const auto *object = godot ? find_in(godot->definitions, "GodotObject") : nullptr;
	const auto *node = godot ? find_in(godot->definitions, "Node") : nullptr;
	std::unordered_map<Expr *, bool> writes; // True for a compound assignment, which also reads the getter.
	walk(p_body, [&](Node *part) {
		const auto report = [&](uint32_t offset, std::string what) {
			result.issues.push_back({ offset, "worker code cannot " + std::move(what) });
		};
		const auto operation = [&](TokenKind op, Expr *left, Expr *right = nullptr) {
			auto *value = engine_value(left, godot);
			if (!value) value = engine_value(right, godot);
			if (value) report(part->offset, "use operator " + quoted(token_kind_spelling(op)) + " on Godot " + quoted(value->name));
		};
		switch (part->kind) {
			case NodeKind::FunctionDecl: case NodeKind::FunctionExpr:
				return false; // Defining a function does not run its body.
			case NodeKind::Assign: {
				auto *assignment = static_cast<Assign *>(part);
				writes[assignment->target] = assignment->op != TokenKind::Assign;
				if (assignment->op != TokenKind::Assign) operation(assignment->op, assignment->target, assignment->value);
			} break;
			case NodeKind::Postfix: writes[static_cast<Postfix *>(part)->operand] = true; break;
			case NodeKind::Unary: {
				auto *prefix = static_cast<Unary *>(part);
				if (prefix->op == TokenKind::Plus || prefix->op == TokenKind::Minus) operation(prefix->op, prefix->operand);
				if (prefix->op == TokenKind::PlusPlus || prefix->op == TokenKind::MinusMinus) writes[prefix->operand] = true;
			} break;
			case NodeKind::Index: {
				const auto *value = engine_value(static_cast<Index *>(part)->object, godot);
				if (value) report(part->offset, "index Godot " + quoted(value->name));
			} break;
			case NodeKind::Binary: {
				auto *binary = static_cast<Binary *>(part);
				switch (binary->op) {
					case TokenKind::Plus: case TokenKind::Minus: case TokenKind::Star: case TokenKind::Slash:
					case TokenKind::Percent: case TokenKind::Equal: case TokenKind::NotEqual: case TokenKind::Less:
					case TokenKind::LessEqual: case TokenKind::Greater: case TokenKind::GreaterEqual:
					case TokenKind::StrictEqual: case TokenKind::StrictNotEqual:
						operation(binary->op, binary->left, binary->right);
						break;
					default: break;
				}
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
					else if (klass->package == godot && node_type(klass, object) && klass->name != "AStar2D") {
						report(part->offset, "construct Godot " + quoted(klass->name));
					}
					result.edges.push_back({ klass, WorkerEdge::Construct });
				}
			} break;
			case NodeKind::Name: case NodeKind::Member: {
				auto *expr = static_cast<Expr *>(part);
				auto *s = resolved(expr);
				if (!s || !s->unit) break;
				auto *member = part->kind == NodeKind::Member ? static_cast<Member *>(part) : nullptr;
				const uint32_t at = member ? member->name_offset : part->offset;
				if (!s->unit->is_declaration &&
						(s->kind == SymbolKind::Variable || (s->kind == SymbolKind::Field && s->is_static()))) {
					if (!s->is_const) report(at, "access mutable global " + quoted(p_compilation.qualified_name(s)));
					else if (shared_constant(p_compilation, *s)) report(at, "access shared constant " + quoted(p_compilation.qualified_name(s)));
				} else if (s->is_static() && !s->is_const && s->owner && s->owner->package == godot &&
						(has_tag(s->owner, "Singleton") || s->owner->name == "FileAccess" || s->owner->name == "DirAccess") &&
						!worker_api::allows(s->owner->name, s->name, false)) {
					report(at, "access Godot singleton " + quoted(s->owner->name));
				} else if (s->is_instance_member() && (node_type(s->owner, node) ||
						(member && member->object->type && member->object->type->kind == Type::Instance && node_type(member->object->type->symbol, node)))) {
					report(at, "access a scene object");
				} else if (unavailable_member(*s, member, object, godot)) {
					const auto &receiver = s->is_static() ? s->owner->name : member->object->type->symbol->name;
					report(at, "use Godot " + quoted(receiver + "." + s->name));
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
