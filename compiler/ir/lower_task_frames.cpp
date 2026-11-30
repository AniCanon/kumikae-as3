#include "lower_task_frames.h"
#include "lower_task_start.h"
#include "async_protocol.h"
#include "lower_frame_code.h"

#include <algorithm>
#include <map>

namespace kas3 {
namespace ir {

namespace {

using frames::Code;
using Awaits = std::vector<std::pair<uint32_t, uint32_t>>;
constexpr uint32_t STATE = async_protocol::COMPLETION_ORDER + 1;
constexpr uint32_t SAVED = STATE + 1;

// The await expression stays in its original try. Both a synchronous result and a resumed one run the
// same TaskRead, so a failed child or an explicit cancellation throws exactly where the source awaited.
void body(Code &code, const Function &p_original, const Awaits &p_awaits, const SequenceSpills &p_spills,
		const std::vector<uint32_t> &p_entries) {
	const uint32_t state = code.reg(Kind::I32);
	const uint32_t test = code.reg(Kind::I32);
	const uint32_t more = code.reg(Kind::Bool);
	const uint32_t done = code.emit(Op::ReturnVoid);
	std::vector<bool> suspended(p_original.code.size());
	for (uint32_t i = 0; i < p_awaits.size(); ++i) {
		const auto at = p_awaits[i].first;
		code.position = p_original.code[at].position;
		suspended[at] = true;
		code.fn.code[at + 1] = { Op::Jump, code.pc(), 0, 0, code.position };
		for (uint32_t r : p_spills.yields[i]) {
			code.emit(Op::SetField, 0, p_spills.field[r], r + frames::OFFSET);
		}
		code.emit(Op::ConstI32, state, i + 1);
		code.emit(Op::SetField, 0, STATE, state);
		code.emit(Op::ReturnVoid);
	}
	for (uint32_t i = 0; i < p_original.code.size(); ++i) {
		const Instruction original = p_original.code[i];
		const Op op = original.op;
		code.position = original.position;
		if (op == Op::GetField && original.c == NONE) {
			code.fn.code[i + 1].b = 0;
			code.fn.code[i + 1].c = async_protocol::COMPLETION_ORDER;
		} else if (op == Op::TaskChild && original.a == original.b) {
			code.fn.code[i + 1].a = 0; // The running task owns a locally started child.
		} else if (op == Op::TaskWait || op == Op::TaskWaitScoped || op == Op::TaskRead) {
			code.fn.code[i + 1].b = 0;
		} else if (op == Op::Arguments || op == Op::ArgMissing) {
			code.fn.code[i + 1] = { Op::Jump, i + 2, 0, 0, code.position };
		} else if (!suspended[i] && (op == Op::Return || op == Op::ReturnVoid)) {
			code.fn.code[i + 1] = { Op::Jump, code.pc(), 0, 0, code.position };
			code.emit(Op::TaskComplete, 0, op == Op::Return ? original.a + frames::OFFSET : NONE);
			code.emit(Op::ReturnVoid);
		}
	}
	code.position = p_original.position;
	Handler unhandled;
	unhandled.start = 1;
	unhandled.end = static_cast<uint32_t>(p_original.code.size() + 1);
	unhandled.target = code.pc();
	unhandled.reg = code.reg(Kind::Any);
	code.fn.handlers.push_back(unhandled); // User catches/finally blocks are checked first.
	code.emit(Op::TaskFail, 0, unhandled.reg);
	code.emit(Op::ReturnVoid);
	code.fn.code[0].a = code.pc();
	code.emit(Op::GetField, state, 0, STATE);
	const uint32_t fresh = frames::none_again(code, state, test, more, NONE);
	code.emit(Op::Jump, done); // An already settled or currently running task cannot resume.
	code.fn.code[fresh].b = code.pc();
	code.emit(Op::ConstI32, test, NONE);
	code.emit(Op::SetField, 0, STATE, test);
	frames::restore(code, p_original, p_spills);
	const uint32_t initial = frames::none_again(code, state, test, more, 0);
	code.emit(Op::Jump, 1);
	code.fn.code[initial].b = code.pc();
	for (uint32_t i = 0; i < p_awaits.size(); ++i) {
		const uint32_t next = frames::none_again(code, state, test, more, i + 1);
		code.emit(Op::Jump, p_awaits[i].second + 1);
		code.fn.code[next].b = code.pc();
	}
	for (uint32_t i = 0; i < p_entries.size(); ++i) {
		const uint32_t next = frames::none_again(code, state, test, more, static_cast<uint32_t>(p_awaits.size()) + 1 + i);
		code.emit(Op::Jump, p_entries[i] + 1);
		code.fn.code[next].b = code.pc();
	}
	code.emit(Op::Jump, done);
}

} // namespace

bool make_task_frame(Module &p_module, uint32_t p_function, uint32_t p_base, const Awaits &p_awaits, std::string_view p_source, uint32_t p_start, bool p_debug) {
	Function original = std::move(p_module.functions[p_function]);
	std::map<uint32_t, uint32_t> payloads;
	for (const auto &in : original.code) {
		if (in.op == Op::TaskSignalWait) payloads.emplace(in.c, 0);
	}
	const bool owned = !original.is_static && original.owner != NONE && !p_module.classes[original.owner].native_base.empty();
	// Stream pull/close methods are internal protocol entries. Their caller needs the frame immediately.
	const bool script = !p_source.empty();
	auto plan = script && !p_debug ? task_promotion_points(original, owned) : TaskStart{};
	const Field &result = p_module.classes[p_base].fields[async_protocol::RESULT];
	plan.result_may_be_task = result.kind == Kind::Any || (result.kind == Kind::Obj && result.klass != NONE &&
			async_protocol::task_name(p_module.classes[result.klass].name));
	// A Godot method with no successful on-stack path has to register with its owner on every call.
	// Enter its body once, without spilling temporaries at artificial promotion states.
	const bool eager = p_debug || (script && owned && !plan.immediate_return && !plan.entries.empty());
	if (eager) plan.entries.clear();
	const auto spills = sequence_spills(original, p_awaits, SAVED + !payloads.empty(), {}, plan.entries, !script || eager, p_debug);
	Class frame = frames::layout(p_module, original, p_base, spills, p_source, "$task:",
			p_debug ? "source-debug-v1" : (eager ? "owned-eager-v1" : (p_start != NONE ? "stack-start-v1" : "")));
	if (!payloads.empty()) {
		frame.fields.insert(frame.fields.begin() + SAVED, { "$signalIndex", Kind::U32 });
		for (auto &[descriptor, slot] : payloads) {
			slot = static_cast<uint32_t>(frame.fields.size());
			Field payload = p_module.classes[descriptor].fields[async_protocol::RESULT];
			payload.name = "$signal" + std::to_string(slot);
			frame.fields.push_back(std::move(payload));
		}
	}
	if (p_debug) {
		for (const auto &local : original.locals) {
			const auto field = spills.field[local.reg];
			if (field != NONE && local.name != async_protocol::DEBUG_GENERATOR) frame.fields[field].name = async_protocol::DEBUG_LOCAL + local.name;
		}
	}
	const uint32_t index = static_cast<uint32_t>(p_module.classes.size());
	if (owned) frame.fields.push_back({ async_protocol::OWNER_SLOT, Kind::I64 });
	if (script && !eager && plan.entries.empty()) {
		frame.methods = p_module.classes[p_base].methods;
		if (p_start != NONE) p_module.functions[p_start] = task_start(original, frame, index, NONE, 0, plan, spills, p_function);
		p_module.functions[p_function] = task_start(original, frame, index, NONE, 0, plan, spills, p_function, true);
		p_module.classes.push_back(std::move(frame));
		return false;
	}
	const uint32_t target = static_cast<uint32_t>(p_module.functions.size());
	Function resume;
	resume.name = frame.name + "/resume";
	resume.file = original.file;
	resume.position = original.position;
	resume.written_in = original.owner != NONE ? original.owner : original.written_in;
	// Keep the lexical class for dynamic member access. The method slot supplies the frame as r0.
	resume.parameters = resume.required = 1;
	resume.parameter_classes = { index };
	resume.registers = { Kind::Obj, Kind::Bool };
	frames::copy_body(resume, original);
	for (auto &in : resume.code) {
		if (in.op == Op::TaskSignalWait || in.op == Op::TaskSignalRead) {
			(in.op == Op::TaskSignalWait ? in.a : in.b) = 0;
			in.c = payloads.at(in.c);
		}
	}
	Code code{ resume, original.position };
	body(code, original, p_awaits, spills, plan.entries);
	frame.methods = { target };
	p_module.functions.push_back(std::move(resume));
	const uint32_t next_state = static_cast<uint32_t>(p_awaits.size()) + 1;
	p_module.functions[p_function] = script && !eager ? task_start(original, frame, index, target, next_state, plan, spills, p_function, true)
										   : frames::factory(original, index, spills, target, owned);
	if (p_start != NONE) {
		// A mixed virtual slot still accepts the shared Any return ABI.
		p_module.functions[p_start] = eager ? frames::boxed_await_entry(p_module.functions[p_function], p_function, frame.name + "/start")
				: task_start(original, frame, index, target, next_state, plan, spills, p_function);
	}
	p_module.classes.push_back(std::move(frame));
	return eager;
}

} // namespace ir
} // namespace kas3
