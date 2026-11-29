#include "lower_task_start.h"
#include "async_protocol.h"
#include "lower_frame_code.h"

#include <algorithm>

namespace kas3::ir {

namespace {
// Before a Godot method can call game code its owner must know about the Task: a callback can free
// that node and run PREDELETE on this same stack. Straight-line work on registers needs no owner link.
bool can_reenter_owner(Op op) {
	switch (op) {
		case Op::Stmt: case Op::ConstI32: case Op::ConstU32: case Op::ConstF64:
		case Op::ConstI64: case Op::ConstBool: case Op::ConstStr: case Op::ConstNull: case Op::Move:
		case Op::I32ToF64: case Op::U32ToF64: case Op::BoolToF64: case Op::F64ToI32: case Op::F64ToU32:
		case Op::I32ToU32: case Op::U32ToI32: case Op::I32ToBool: case Op::U32ToBool: case Op::F64ToBool:
		case Op::AddF64: case Op::SubF64: case Op::MulF64: case Op::DivF64: case Op::ModF64: case Op::NegF64:
		case Op::BitAnd: case Op::BitOr: case Op::BitXor: case Op::Shl: case Op::Shr: case Op::UShr:
		case Op::LtF64: case Op::LeF64: case Op::EqF64: case Op::EqBool: case Op::EqRef: case Op::Not:
		case Op::Jump: case Op::JumpIf: case Op::JumpIfNot: case Op::GetField: case Op::ArgMissing:
		case Op::Return: case Op::ReturnVoid: case Op::AnyConst: case Op::Arguments: return false;
		default: return true;
	}
}

bool frame_operation(Op op) {
	return op == Op::TaskChild || op == Op::TaskWait || op == Op::TaskWaitScoped || op == Op::TaskRead ||
			op == Op::TaskSignalWait || op == Op::TaskSignalRead;
}
// The lowerer assigns each rethrowing finally its own error register. Only a promotion
// in its cleanup can separate that saved exception trace from the matching rethrow.
bool promotes_in_cleanup(const Function &p_fn, const Handler &p_handler, bool p_owned) {
	for (size_t pc = p_handler.target; pc < p_fn.code.size(); ++pc) {
		const auto &in = p_fn.code[pc];
		if (in.op == Op::Rethrow && in.a == p_handler.reg) return false;
		if (frame_operation(in.op) || (p_owned && can_reenter_owner(in.op))) return true;
	}
	return true;
}
} // namespace

TaskStart task_promotion_points(const Function &p_original, bool p_owned) {
	TaskStart plan;
	plan.reachable.resize(p_original.code.size());
	std::vector<int32_t> protected_region(p_original.code.size() + 1);
	// A rethrowing finally keeps its original exception trace on the active invocation. Enter
	// its protected region with a frame when transferring control could split that trace.
	std::vector<uint32_t> work{ 0 };
	for (const auto &handler : p_original.handlers) {
		work.push_back(handler.target);
		if (!handler.rethrows || !promotes_in_cleanup(p_original, handler, p_owned)) continue;
		++protected_region[handler.start];
		--protected_region[handler.end];
	}
	for (size_t i = 1; i < protected_region.size(); ++i) protected_region[i] += protected_region[i - 1];
	while (!work.empty()) {
		const uint32_t pc = work.back();
		work.pop_back();
		if (pc >= plan.reachable.size() || plan.reachable[pc]) continue;
		plan.reachable[pc] = true;
		const auto &in = p_original.code[pc];
		// A direct await of an already completed call checks the current Task for cancellation. A
		// stack-only invocation has no exposed handle, owning node or registered parent yet.
		if (!protected_region[pc] && in.op == Op::GetField && in.c == NONE && pc + 3 < p_original.code.size()) {
			const auto &flag = p_original.code[pc + 1], &branch = p_original.code[pc + 2], &read = p_original.code[pc + 3];
			if (flag.op == Op::I64ToBool && flag.b == in.a && branch.op == Op::JumpIfNot && branch.a == flag.a &&
					read.op == Op::TaskRead && read.c == NONE) {
				plan.ready_checks.emplace_back(pc, branch.b);
				work.push_back(branch.b);
				continue;
			}
			if (flag.op == Op::I64ToBool && flag.b == in.a && branch.op == Op::JumpIf && branch.a == flag.a) {
				plan.ready_checks.emplace_back(pc, pc + 3);
				work.push_back(pc + 3);
				continue;
			}
		}
		if (protected_region[pc] || frame_operation(in.op) || (p_owned && can_reenter_owner(in.op)) ||
				(in.op == Op::GetField && in.c == NONE)) {
			if (!protected_region[pc] && !p_owned && in.op == Op::TaskChild && in.a == in.b) {
				plan.scoped_checks.push_back(static_cast<uint32_t>(plan.entries.size()));
				work.push_back(pc + 1);
			}
			plan.entries.push_back(pc);
			continue;
		}
		if (in.op == Op::Return || in.op == Op::ReturnVoid) {
			plan.immediate_return = true;
			continue;
		}
		if (in.op == Op::Throw || in.op == Op::Rethrow) continue;
		work.push_back(in.op == Op::Jump ? in.a : pc + 1);
		if (in.op == Op::JumpIf || in.op == Op::JumpIfNot) work.push_back(in.b);
	}
	return plan;
}

Function task_start(const Function &p_original, const Class &p_frame, uint32_t p_class, uint32_t p_resume,
		uint32_t p_first_state, const TaskStart &p_plan, const SequenceSpills &p_spills, uint32_t p_source_function, bool p_exposed) {
	Function start = p_original;
	if (!p_exposed) {
		start.name = p_frame.name + "/start";
		start.is_public = false;
	}
	start.result = p_exposed ? Kind::Obj : Kind::Any;
	frames::Code code{ start, start.position };
	const uint32_t frame = code.reg(Kind::Obj);
	const uint32_t state = code.reg(Kind::I32);
	const uint32_t result = p_exposed ? frame : code.reg(Kind::Any);
	const bool owned = !p_frame.fields.empty() && p_frame.fields.back().name == async_protocol::OWNER_SLOT;
	auto return_frame = [&] {
		if (!p_exposed) code.emit(Op::ToAny, result, frame);
		code.emit(Op::Return, result);
	};
	auto complete = [&](uint32_t value) {
		code.emit(Op::New, frame, p_class);
		code.emit(Op::ConstI32, state, NONE);
		code.emit(Op::SetField, frame, async_protocol::COMPLETION_ORDER + 1, state);
		code.emit(Op::TaskComplete, frame, value);
		return_frame();
	};
	const uint32_t arguments = static_cast<uint32_t>(start.argument_lists.size());
	start.argument_lists.push_back({ frame });
	for (const auto &[pc, ready] : p_plan.ready_checks) start.code[pc] = { Op::Jump, ready, 0, 0, start.code[pc].position };
	std::vector<Instruction> defaults;
	if (!p_plan.entries.empty()) {
		for (const auto &in : p_original.code) {
			if (in.op == Op::ArgMissing && p_spills.field[in.a] != NONE) defaults.push_back(in);
		}
	}
	for (uint32_t i = 0; i < p_plan.entries.size(); ++i) {
		const uint32_t at = p_plan.entries[i];
		code.position = start.code[at].position;
		start.code[at] = { Op::Jump, code.pc(), 0, 0, code.position };
		if (std::binary_search(p_plan.scoped_checks.begin(), p_plan.scoped_checks.end(), i)) {
			const uint32_t child = p_original.code[at].b;
			const uint32_t flag = code.reg(Kind::Bool);
			code.emit(Op::ObjToBool, flag, child);
			const uint32_t absent = code.emit(Op::JumpIfNot, flag);
			code.emit(Op::GetField, state, child, async_protocol::STATUS);
			code.emit(Op::I32ToBool, flag, state);
			code.emit(Op::JumpIf, flag, at + 1); // A settled child has no cancellation edge to register.
			start.code[absent].b = code.pc();
		}
		code.emit(Op::New, frame, p_class);
		if (owned) code.emit(Op::TaskOwn, frame, 0);
		// A default expression can enter game code before the next default was checked. A
		// resumed call no longer owns the original argument count.
		for (const auto &in : defaults) code.emit(Op::ArgMissing, in.a, in.b);
		for (const uint32_t r : p_spills.entries[i]) code.emit(Op::SetField, frame, p_spills.field[r], r);
		code.emit(Op::ConstI32, state, p_first_state + i);
		code.emit(Op::SetField, frame, async_protocol::COMPLETION_ORDER + 1, state);
		code.emit(Op::Call, NONE, p_resume, arguments);
		return_frame();
	}
	for (uint32_t pc = 0; pc < p_original.code.size(); ++pc) {
		const auto &in = p_original.code[pc];
		if (!p_plan.reachable[pc]) {
			// Source labels retain their indices. No path can return from the materialized continuation here.
			start.code[pc] = { Op::Return, result, 0, 0, in.position };
			continue;
		}
		if (!p_exposed && in.op == Op::Arguments && start.code[pc].op == Op::Arguments) {
			start.code[pc] = { Op::SourceArguments, in.a, p_source_function, 0, in.position };
		}
		if (start.code[pc].op == Op::Jump || (in.op != Op::Return && in.op != Op::ReturnVoid)) continue;
		code.position = in.position;
		start.code[pc] = { Op::Jump, code.pc(), 0, 0, code.position };
		if (p_exposed) {
			complete(in.op == Op::Return ? in.a : NONE);
			continue;
		}
		if (in.op == Op::Return) code.emit(p_original.registers[in.a] == Kind::Any ? Op::Move : Op::ToAny, result, in.a);
		else code.emit(Op::AnyConst, result);
		if (in.op == Op::Return && p_original.result == Kind::Any) {
			// A caller can return the very kind of Task used to signal suspension. Preserve its
			// identity as the payload of a settled outer Task; never await it a second time.
			const uint32_t collides = code.reg(Kind::Bool);
			code.emit(Op::AnyIs, collides, result, p_frame.base);
			const uint32_t ordinary = code.emit(Op::JumpIfNot, collides);
			complete(in.a);
			start.code[ordinary].b = code.pc();
		}
		code.emit(Op::Return, result);
	}
	start.virtual_receivers.erase(std::remove_if(start.virtual_receivers.begin(), start.virtual_receivers.end(),
			[&](const auto &site) { return start.code[site.first].op != Op::CallVirtual; }), start.virtual_receivers.end());
	// A failure is a settled Task. Reading it at the caller's await preserves exception and cancellation ordering.
	Handler failed;
	failed.end = static_cast<uint32_t>(p_original.code.size());
	failed.target = code.pc();
	failed.reg = code.reg(Kind::Any);
	start.handlers.push_back(failed);
	code.emit(Op::New, frame, p_class);
	code.emit(Op::TaskFail, frame, failed.reg);
	return_frame();
	return start;
}

} // namespace kas3::ir
