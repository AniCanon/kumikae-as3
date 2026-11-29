#include "lower_tasks.h"
#include "lower_calls.h"
#include "lower_expressions.h"
#include "lower_frame_code.h"
#include "async_protocol.h"
#include "lower_sequences.h"
#include "lower_streams.h"
#include "lower_task_frames.h"

namespace kas3 {
namespace ir {

uint32_t Tasks::base(const Type *p_task) {
	if (const auto known = l_.task_classes_.find(p_task); known != l_.task_classes_.end()) {
		return known->second;
	}
	// Cancellation may arrive from the host even when the program has no typed catch for it.
	if (Symbol *cancelled = l_.compilation_.builtin("Cancelled")) {
		uint32_t token;
		l_.class_index(cancelled, &token);
	}
	const Type *value = p_task->element;
	const bool empty = value->kind == Type::Void;
	Kind kind = Kind::Any;
	if (!empty) {
		l_.kind_of(value, &kind);
	}
	Class task;
	task.name = empty ? "Task" : "Task.<" + Sequences(l_).element_name(value) + ">";
	Field result{ "$result", kind };
	if (kind == Kind::Obj) {
		result.klass = l_.check_for(value, kind).value_or(NONE);
	}
	if (is_engine(kind) && value->symbol) {
		result.engine_type = godot_name(value->symbol->name, {}).value_or("");
	}
	task.fields = { { "$status", Kind::I32 }, std::move(result), { "$error", Kind::Any }, { "$completedAt", Kind::I64 } };
	const uint32_t index = static_cast<uint32_t>(l_.module_.classes.size());
	l_.task_classes_[p_task] = index;
	Function resume;
	resume.name = task.name + "/$resume";
	resume.file = l_.file(l_.unit_);
	resume.owner = index;
	resume.required = resume.parameters = 1;
	resume.registers = { Kind::Obj };
	resume.code = { { Op::ReturnVoid } };
	task.methods = { static_cast<uint32_t>(l_.module_.functions.size()) };
	l_.module_.functions.push_back(std::move(resume));
	l_.module_.classes.push_back(std::move(task));
	return index;
}

std::optional<uint32_t> Tasks::call(Call *p_call) {
	if (p_call->callee->kind != NodeKind::Member) {
		return std::nullopt;
	}
	auto *member = static_cast<Member *>(p_call->callee);
	const uint32_t at = p_call->offset;
	const Type *receiver = member->object->type;
	if (receiver && receiver->kind == Type::Task && member->name == "cancel" && !p_call->arguments.count) {
		const uint32_t task = l_.expression(member->object, Kind::Obj);
		l_.emit(Op::NullCheck, at, task);
		l_.emit(Op::TaskCancel, at, task);
		return 0;
	}
	if (member->name == "stream" && l_.signal_ && receiver && receiver->symbol == l_.signal_ && p_call->type->kind == Type::Stream) {
		return Streams(l_).signal(member->object, p_call->arguments.count ? p_call->arguments[0] : nullptr, p_call->type, at);
	}
	const Symbol *owner = l_.callee_symbol(member->object);
	if (member->name == "supportsWorkerType" && owner && owner->unit && owner->unit->is_builtin &&
			owner->name == "Task" && p_call->arguments.count == 1) {
		const uint32_t name = l_.expression(p_call->arguments[0], Kind::Str);
		const uint32_t out = l_.reg(Kind::Bool);
		l_.emit(Op::WorkerSupports, at, out, name);
		return out;
	}
	if (member->name == "results" && owner && owner->unit && owner->unit->is_builtin && owner->name == "Task" &&
			p_call->arguments.count == 1 && p_call->type->kind == Type::Stream) {
		const uint32_t tasks = l_.expression(p_call->arguments[0], Kind::Obj);
		const uint32_t stream = l_.reg(Kind::Obj);
		l_.emit(Op::New, at, stream, Streams(l_).buffered(p_call->type));
		l_.emit(Op::StreamResults, at, stream, tasks);
		return stream;
	}
	if ((member->name != "delay" && member->name != "all" && member->name != "any") ||
			p_call->arguments.count != 1 || !owner || !owner->unit || !owner->unit->is_builtin ||
			owner->name != "Task" || p_call->type->kind != Type::Task) {
		return std::nullopt;
	}
	const bool delay = member->name == "delay";
	const uint32_t input = l_.expression(p_call->arguments[0], delay ? Kind::F64 : Kind::Obj);
	const uint32_t task = l_.reg(Kind::Obj);
	l_.emit(Op::New, at, task, base(p_call->type));
	l_.emit(delay ? Op::TaskDelay : member->name == "all" ? Op::TaskAll : Op::TaskAny, at, task, input);
	return task;
}

uint32_t Tasks::await(Expr *p_operand, const Type *p_result, uint32_t p_position) {
	const bool signal = p_operand->type && p_operand->type->kind == Type::Instance && l_.signal_ && p_operand->type->symbol == l_.signal_;
	if (!l_.async_ || !p_operand->type || (p_operand->type->kind != Type::Task && !signal)) {
		l_.refuse(p_position, "awaiting this value");
		return l_.default_value(Kind::Any, p_position);
	}
	if (p_operand->kind == NodeKind::Call) {
		auto *call = static_cast<Call *>(p_operand);
		Symbol *symbol = l_.callee_symbol(call->callee);
		if (auto target = l_.awaited_calls_.find(call); target != l_.awaited_calls_.end()) {
			const auto &entry = target->second;
			if (!entry.scalar) return await_start(call, symbol, entry.index, p_result, p_position, entry.dispatch);
			const uint32_t result = Calls(l_).script_call(call, symbol, entry.index, p_result, entry.dispatch);
			check_cancel(result, p_position);
			return result;
		}
	}
	if (signal) {
		l_.vector_class(l_.compilation_.instance_type(l_.array_)); // Several arguments arrive in an Array.
		const uint32_t input = l_.expression(p_operand, Kind::Val);
		Kind kind = Kind::Void;
		l_.kind_of(p_result, &kind);
		const uint32_t value = kind == Kind::Void ? NONE : l_.engine_reg(kind, p_result);
		// The frame transform replaces the Task result descriptor with a typed payload field.
		const uint32_t descriptor = base(l_.compilation_.task_type(p_result));
		l_.emit(Op::TaskSignalWait, p_position, input, input, descriptor);
		const uint32_t pending = l_.emit(Op::ReturnVoid, p_position);
		l_.awaits_.emplace_back(pending, l_.here());
		l_.emit(Op::TaskSignalRead, p_position, value, NONE, descriptor);
		return value == NONE ? 0 : value;
	}
	const uint32_t child = l_.reg(Kind::Obj);
	// An immediately awaited fresh task cannot escape to another owner. Its wait records the scope
	// in one step. Streams own their children across pulls, separately from the Task doing this wait.
	const bool scoped = p_operand->kind == NodeKind::Call && l_.scoped_calls_.count(p_operand) && l_.result_type_->kind != Type::Stream;
	const uint32_t value = scoped ? Expressions(l_).evaluate(p_operand, Kind::Obj) : l_.expression(p_operand, Kind::Obj);
	l_.emit(Op::Move, p_position, child, value);
	return wait(child, p_result, p_position, scoped);
}

uint32_t Tasks::wait(uint32_t child, const Type *p_result, uint32_t p_position, bool p_scoped) {
	Kind kind = Kind::Any;
	l_.kind_of(p_result, &kind);
	const uint32_t value = kind == Kind::Void ? NONE : l_.engine_reg(kind, p_result);
	const uint32_t ready = l_.reg(Kind::Bool);
	// A fulfilled child's typed result is already in its frame. Pending, failed and cancelled
	// awaits use the scheduler path below, which also owns the diagnostic for a null Task.
	l_.emit(Op::ObjToBool, p_position, ready, child);
	const uint32_t absent = l_.emit(Op::JumpIfNot, p_position, ready);
	const uint32_t status = l_.reg(Kind::I32);
	const uint32_t expected = l_.reg(Kind::I32);
	l_.emit(Op::GetField, p_position, status, child, async_protocol::STATUS);
	l_.emit(Op::ConstI32, p_position, expected, async_protocol::FULFILLED);
	l_.emit(Op::BitXor, p_position, status, status, expected);
	l_.emit(Op::I32ToBool, p_position, ready, status);
	const uint32_t unfinished = l_.emit(Op::JumpIf, p_position, ready);
	const uint32_t flag = l_.reg(Kind::I64);
	l_.emit(Op::GetField, p_position, flag, child, NONE); // Rewritten to the running frame's cancellation flag.
	l_.emit(Op::I64ToBool, p_position, ready, flag);
	const uint32_t cancelled = l_.emit(Op::JumpIf, p_position, ready);
	if (value != NONE) l_.emit(Op::GetField, p_position, value, child, async_protocol::RESULT);
	const uint32_t fulfilled = l_.emit(Op::Jump, p_position);
	for (auto branch : { absent, unfinished, cancelled }) l_.patch(branch, l_.here());
	// The transform replaces the second operand with the running frame after source registers are shifted.
	l_.emit(p_scoped ? Op::TaskWaitScoped : Op::TaskWait, p_position, ready, child, child);
	const uint32_t immediate = l_.emit(Op::JumpIf, p_position, ready, 0);
	const uint32_t pending = l_.emit(Op::ReturnVoid, p_position);
	l_.patch(immediate, l_.here());
	l_.awaits_.emplace_back(pending, l_.here());
	l_.emit(Op::TaskRead, p_position, value, child, child);
	l_.patch(fulfilled, l_.here());
	return value == NONE ? 0 : value;
}

// Heterogeneous dispatch returns either an immediate value or a real Task. Retag the leaf body or
// the ordinary factory itself so supplied-argument counts, default expressions and throws stay intact.
static Function boxed_await_entry(const Function &p_function) {
	Function fn = p_function;
	fn.name += "$await";
	fn.is_public = false;
	fn.result = Kind::Any;
	frames::Code code{ fn, fn.position };
	const uint32_t value = code.reg(Kind::Any);
	for (uint32_t pc = 0; pc < p_function.code.size(); ++pc) {
		const auto &in = p_function.code[pc];
		if (in.op != Op::Return) continue;
		code.position = in.position;
		fn.code[pc] = { Op::Jump, code.pc(), 0, 0, in.position };
		code.emit(Op::ToAny, value, in.a);
		code.emit(Op::Return, value);
	}
	return fn;
}

void Tasks::finish(FunctionDecl *p_decl) {
	if (l_.result_type_->kind == Type::Stream) {
		Streams(l_).finish(p_decl);
		return;
	}
	if (auto it = l_.ready_bodies_.find(p_decl); it != l_.ready_bodies_.end()) {
		auto &body = l_.module_.functions[it->second];
		body = l_.fn();
		body.name += "$immediate";
	}
	const bool leaf = scalar_leaf(p_decl);
	const auto boxed = l_.boxed_await_bodies_.find(p_decl);
	if (boxed != l_.boxed_await_bodies_.end() && leaf) l_.module_.functions[boxed->second] = boxed_await_entry(l_.fn());
	const uint32_t klass = base(l_.compilation_.task_type(l_.result_type_));
	const std::string_view source = l_.unit_->source.text();
	const auto start = l_.start_bodies_.find(p_decl);
	make_task_frame(l_.module_, l_.function_index_, klass, l_.awaits_, source.substr(p_decl->offset, p_decl->end - p_decl->offset),
			start == l_.start_bodies_.end() ? NONE : start->second);
	if (boxed != l_.boxed_await_bodies_.end() && !leaf) l_.module_.functions[boxed->second] = boxed_await_entry(l_.fn());
}

} // namespace ir
} // namespace kas3
