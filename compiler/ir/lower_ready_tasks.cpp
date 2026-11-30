#include "lower_tasks.h"
#include "lower_await_dispatch.h"
#include "lower_calls.h"

namespace kas3::ir {

// A directly awaited scalar expression can run as an ordinary typed function. Restrict this to
// non-throwing arithmetic so exceptions and cancellation keep their ordering at the await site.
bool Tasks::scalar_leaf(FunctionDecl *p_decl) const {
	if (!p_decl->is_async || !p_decl->body || p_decl->body->statements.count != 1 ||
			p_decl->body->statements[0]->kind != NodeKind::Return || !p_decl->return_type) return false;
	auto numeric = [](const Type *type) {
		if (!type || !type->symbol || !type->symbol->unit || !type->symbol->unit->is_builtin) return false;
		const auto name = type->symbol->name;
		return name == "int" || name == "uint" || name == "float" || name == "Number" || name == "Boolean" || name == "byte";
	};
	if (!numeric(l_.compilation_.type_of(p_decl->return_type))) return false;
	for (const auto &param : p_decl->parameters) {
		if (!param.type || !numeric(l_.compilation_.type_of(param.type)) || param.is_rest || param.default_value) return false;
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

bool Tasks::can_start(FunctionDecl *p_decl) const {
	return p_decl->is_async && !p_decl->is_generator && p_decl->body;
}

void Tasks::prepare_ready(const std::vector<Unit *> &p_units) {
	AwaitDispatch dispatch(l_);
	for (Unit *unit : p_units) prepare_ready(*unit, dispatch);
}

void Tasks::prepare_ready(Unit &p_unit, AwaitDispatch &p_dispatch) {
	walk(p_unit.tree, [&](Node *node) {
		if (node->kind == NodeKind::FunctionDecl && static_cast<FunctionDecl *>(node)->is_async) l_.has_async_functions_ = true;
		if (l_.debugging_ || node->kind != NodeKind::Await) return;
		Expr *operand = static_cast<Await *>(node)->value;
		if (!operand || operand->kind != NodeKind::Call) return;
		auto *call = static_cast<Call *>(operand);
		Symbol *symbol = l_.callee_symbol(call->callee);
		const auto entry = p_dispatch.target(call, symbol);
		if (entry.index != NONE) l_.awaited_calls_.emplace(call, entry);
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

uint32_t Tasks::await_start(Call *p_call, Symbol *p_symbol, uint32_t p_start, const Type *p_result, uint32_t p_position, Op p_dispatch) {
	const uint32_t value = Calls(l_).script_call(p_call, p_symbol, p_start, l_.compilation_.any_type(), p_dispatch);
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
	if (p_result->kind != Type::Void) {
		const Kind kind = l_.kind_at(result);
		if (kind == Kind::Any) l_.emit(Op::Move, p_position, result, value);
		else l_.emit(Op::FromAny, p_position, result, value, is_engine(kind) ? l_.check_for(p_result, kind).value_or(NONE) : NONE);
	}
	l_.patch(done, l_.here());
	return result;
}

void Tasks::bind_eager_calls() {
	// A recursive or forward call was emitted before its callee's promotion points were known.
	// The direct factory has the same arguments and always supplies the object await_start tests for.
	if (l_.eager_factories_.empty()) return;
	for (auto &fn : l_.module_.functions) {
		for (uint32_t pc = 0; pc + 3 < fn.code.size(); ++pc) {
			auto &call = fn.code[pc];
			if (call.op != Op::Call) continue;
			const auto target = l_.eager_factories_.find(call.b);
			if (target == l_.eager_factories_.end()) continue;
			auto &test = fn.code[pc + 1];
			const auto &branch = fn.code[pc + 2], &unbox = fn.code[pc + 3];
			if (test.op != Op::AnyIs || test.b != call.a || branch.op != Op::JumpIfNot || branch.a != test.a ||
					unbox.op != Op::FromAny || unbox.b != call.a || unbox.c != test.c) continue;
			call.b = target->second;
			call.a = unbox.a;
			test = { Op::Jump, pc + 4, 0, 0, test.position };
		}
	}
}

} // namespace kas3::ir
