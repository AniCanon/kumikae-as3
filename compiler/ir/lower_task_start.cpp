#include "lower_task_start.h"
#include "async_protocol.h"
#include "lower_frame_code.h"

#include <algorithm>

namespace kas3::ir {

TaskStart task_promotion_points(const Function &p_original) {
	TaskStart plan;
	plan.reachable.resize(p_original.code.size());
	std::vector<int32_t> protected_region(p_original.code.size() + 1);
	for (const auto &handler : p_original.handlers) {
		++protected_region[handler.start];
		--protected_region[handler.end];
	}
	for (size_t i = 1; i < protected_region.size(); ++i) protected_region[i] += protected_region[i - 1];
	std::vector<uint32_t> work{ 0 };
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
		}
		// Enter a protected region with its real frame. Rethrows and catch stack traces stay on it.
		if (protected_region[pc] || in.op == Op::TaskChild || in.op == Op::TaskWait || in.op == Op::TaskWaitScoped || in.op == Op::TaskRead ||
				in.op == Op::TaskSignalWait || in.op == Op::TaskSignalRead || (in.op == Op::GetField && in.c == NONE)) {
			plan.entries.push_back(pc);
			continue;
		}
		if (in.op == Op::Return || in.op == Op::ReturnVoid || in.op == Op::Throw || in.op == Op::Rethrow) continue;
		work.push_back(in.op == Op::Jump ? in.a : pc + 1);
		if (in.op == Op::JumpIf || in.op == Op::JumpIfNot) work.push_back(in.b);
	}
	return plan;
}

Function task_start(const Function &p_original, const Class &p_frame, uint32_t p_class, uint32_t p_resume,
		uint32_t p_first_state, const TaskStart &p_plan, const SequenceSpills &p_spills) {
	Function start = p_original;
	start.name = p_frame.name + "/start";
	start.is_public = false;
	start.handlers.clear();
	start.result = Kind::Any;
	frames::Code code{ start, start.position };
	const uint32_t frame = code.reg(Kind::Obj);
	const uint32_t state = code.reg(Kind::I32);
	const uint32_t result = code.reg(Kind::Any);
	const uint32_t arguments = static_cast<uint32_t>(start.argument_lists.size());
	start.argument_lists.push_back({ frame });
	for (const auto &[pc, ready] : p_plan.ready_checks) start.code[pc] = { Op::Jump, ready, 0, 0, start.code[pc].position };
	for (uint32_t i = 0; i < p_plan.entries.size(); ++i) {
		const uint32_t at = p_plan.entries[i];
		code.position = start.code[at].position;
		start.code[at] = { Op::Jump, code.pc(), 0, 0, code.position };
		code.emit(Op::New, frame, p_class);
		for (const uint32_t r : p_spills.entries[i]) code.emit(Op::SetField, frame, p_spills.field[r], r);
		code.emit(Op::ConstI32, state, p_first_state + i);
		code.emit(Op::SetField, frame, async_protocol::COMPLETION_ORDER + 1, state);
		code.emit(Op::Call, NONE, p_resume, arguments);
		code.emit(Op::ToAny, result, frame);
		code.emit(Op::Return, result);
	}
	for (uint32_t pc = 0; pc < p_original.code.size(); ++pc) {
		const auto &in = p_original.code[pc];
		if (!p_plan.reachable[pc]) {
			// Source labels retain their indices. No path can return from the materialized continuation here.
			start.code[pc] = { Op::Return, result, 0, 0, in.position };
			continue;
		}
		if (start.code[pc].op == Op::Jump || (in.op != Op::Return && in.op != Op::ReturnVoid)) continue;
		code.position = in.position;
		start.code[pc] = { Op::Jump, code.pc(), 0, 0, code.position };
		if (in.op == Op::Return) code.emit(Op::ToAny, result, in.a);
		else code.emit(Op::AnyConst, result);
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
	code.emit(Op::ToAny, result, frame);
	code.emit(Op::Return, result);
	return start;
}

} // namespace kas3::ir
