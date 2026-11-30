#include "lower_sequence_frames.h"
#include "async_protocol.h"
#include "lower_frame_code.h"
#include "lower_stream_frames.h"

namespace kas3 {
namespace ir {

using frames::Code;
using frames::OFFSET;
using frames::none_again;

namespace {

// The first field comes from Sequence.<T>. A fresh frame has state zero; positive states name yields.
// An active or exhausted frame has state -1 so a reentrant caller cannot enter the same continuation.
constexpr uint32_t CURRENT = 0;

using Yields = std::vector<std::pair<uint32_t, uint32_t>>;

void dispatch(Code &p_code, const Yields &p_yields, const std::vector<uint32_t> &p_states, uint32_t p_state, uint32_t p_test, uint32_t p_bool, uint32_t p_done) {
	const uint32_t first = none_again(p_code, p_state, p_test, p_bool, 0);
	p_code.emit(Op::JumpIf, 1, p_done);
	p_code.emit(Op::Jump, 1); // First ordinary advance enters the function body.
	p_code.fn.code[first].b = p_code.pc();
	for (uint32_t i = 0; i < p_yields.size(); ++i) {
		const auto [yield, resume] = p_yields[i];
		const uint32_t next = none_again(p_code, p_state, p_test, p_bool, p_states[i]);
		p_code.emit(Op::JumpIf, 1, yield + 2); // Close follows the source's return through finally.
		p_code.emit(Op::Jump, resume + 1);
		p_code.fn.code[next].b = p_code.pc();
	}
	p_code.emit(Op::Jump, p_done);
}

void finish_step(Function &r_step, const Function &p_source, const Yields &p_yields, Kind p_element, const SequenceSpills &p_spills, uint32_t p_state_field, const Yields &p_awaits, bool p_stream) {
	std::vector<bool> pending(p_source.code.size());
	for (const auto &point : p_awaits) {
		pending[point.first] = true;
	}
	Code code{ r_step, p_source.position };
	const uint32_t state = code.reg(Kind::I32);
	const uint32_t test = code.reg(Kind::I32);
	const uint32_t result = code.reg(Kind::Bool);
	const uint32_t done = code.emit(Op::ConstBool, result, 0);
	code.emit(Op::Return, result);
	for (uint32_t i = 0; i < p_source.code.size(); ++i) {
		const Op op = p_source.code[i].op;
		if (op == Op::TaskChild) r_step.code[i + 1].a = 0; // The stream owns children across pulls.
		if (op == Op::ReturnVoid && !pending[i]) {
			r_step.code[i + 1] = { Op::Jump, done, 0, 0, p_source.code[i].position };
		} else if (op == Op::Arguments || op == Op::ArgMissing) {
			r_step.code[i + 1] = { Op::Jump, i + 2, 0, 0, p_source.code[i].position };
		}
	}
	std::vector<uint32_t> states;
	for (uint32_t i = 0; i < p_yields.size(); ++i) {
		const auto [yield, resume] = p_yields[i];
		// A plain sequence whose close goes straight to return needs no scheduler reference.
		// -1 is exhausted. Other negative states can still be advanced or explicitly closed.
		const bool cleanup = p_stream || p_source.code[yield + 1].op != Op::ReturnVoid;
		states.push_back(cleanup ? i + 1 : ~uint32_t(i + 1));
		code.position = p_source.code[yield].position;
		r_step.code[yield + 1] = { Op::Jump, code.pc(), 0, 0, code.position };
		code.emit(Op::JumpIf, 1, resume + 1); // A yield reached while closing cannot suspend the cleanup.
		for (uint32_t r : p_spills.yields[i]) {
			code.emit(Op::SetField, 0, p_spills.field[r], r + OFFSET);
		}
		code.emit(Op::SetField, 0, CURRENT, p_source.code[yield].a + OFFSET);
		code.emit(Op::ConstI32, state, states[i]);
		code.emit(Op::SetField, 0, p_state_field, state);
		code.emit(Op::ConstBool, result, 1);
		code.emit(Op::Return, result);
	}
	code.position = p_source.position;
	r_step.code[0].a = code.pc();
	code.emit(Op::GetField, state, 0, p_state_field);
	const uint32_t open = none_again(code, state, test, result, NONE);
	code.emit(Op::Jump, done);
	r_step.code[open].b = code.pc();
	code.emit(Op::ConstI32, test, NONE);
	code.emit(Op::SetField, 0, p_state_field, test);
	// Held values live either in the running registers or in the suspended frame. On a throw or a close
	// the normal function epilogue releases the running registers, even when the sequence object survives.
	frames::restore(code, p_source, p_spills, CURRENT, p_element);
	dispatch(code, p_yields, states, state, test, result, done);
}

Function entry(const Function &p_step, uint32_t p_owner, uint32_t p_target, bool p_close) {
	Function f;
	f.name = p_step.name + (p_close ? "/close" : "/advance");
	f.file = p_step.file;
	f.position = p_step.position;
	f.owner = p_owner;
	f.parameters = f.required = 1;
	f.registers = { Kind::Obj, Kind::Bool };
	f.result = p_close ? Kind::Void : Kind::Bool;
	f.argument_lists = { { 0, 1 } };
	Code code{ f, f.position };
	code.emit(Op::ConstBool, 1, p_close);
	code.emit(Op::Call, p_close ? NONE : 1, p_target, 0);
	code.emit(p_close ? Op::ReturnVoid : Op::Return, 1);
	return f;
}

void generator(Module &p_module, uint32_t p_factory, uint32_t p_base, const Yields &p_yields, const Yields &p_awaits,
		std::string_view p_source, uint32_t p_pull, uint32_t p_close, bool p_debug) {
	Function source = std::move(p_module.functions[p_factory]);
	const uint32_t state = static_cast<uint32_t>(p_module.classes[p_base].fields.size());
	const SequenceSpills spills = sequence_spills(source, p_yields, state + 1, p_awaits, {}, true, p_debug);
	Class frame = frames::layout(p_module, source, p_base, spills, p_source, p_pull == NONE ? "$sequence:" : "$stream:", p_debug ? "source-debug-v1" : "");
	const uint32_t index = static_cast<uint32_t>(p_module.classes.size());
	p_module.functions[p_factory] = frames::factory(source, index, spills);
	const bool owned = p_pull != NONE && !source.is_static && source.owner != NONE && !p_module.classes[source.owner].native_base.empty();
	if (owned) {
		auto &factory = p_module.functions[p_factory];
		const uint32_t slot = static_cast<uint32_t>(frame.fields.size());
		frame.fields.push_back({ "$ownerScript", Kind::Obj, source.owner });
		factory.code.insert(factory.code.begin() + 1, { Op::SetField, factory.parameters, slot, 0, factory.position });
	}
	Function step;
	step.file = source.file;
	step.position = source.position;
	step.name = frame.name + "/step";
	step.is_static = true;
	step.written_in = source.owner != NONE ? source.owner : source.written_in;
	step.parameters = step.required = 2;
	step.registers = { Kind::Obj, Kind::Bool };
	step.parameter_classes = { index };
	step.result = Kind::Bool;
	if (p_debug) step.locals.push_back({ async_protocol::DEBUG_GENERATOR, 0 });
	frames::copy_body(step, source);
	finish_step(step, source, p_yields, frame.fields[CURRENT].kind, spills, state, p_awaits, p_pull != NONE);
	const uint32_t target = static_cast<uint32_t>(p_module.functions.size());
	frame.methods = { target + 1, target + 2 };
	p_module.functions.push_back(std::move(step));
	p_module.classes.push_back(std::move(frame));
	if (p_pull != NONE) {
		stream_entries(p_module, index, target, p_pull, p_close, p_awaits, p_debug);
	} else {
		p_module.functions.push_back(entry(p_module.functions[target], index, target, false));
		p_module.functions.push_back(entry(p_module.functions[target], index, target, true));
	}
}

} // namespace

void make_sequence_frame(Module &p_module, uint32_t p_factory, uint32_t p_base, const Yields &p_yields, std::string_view p_source, bool p_debug) {
	generator(p_module, p_factory, p_base, p_yields, {}, p_source, NONE, NONE, p_debug);
}

void make_stream_frame(Module &p_module, uint32_t p_factory, uint32_t p_base, const Yields &p_yields, const Yields &p_awaits,
		std::string_view p_source, uint32_t p_pull_task, uint32_t p_close_task, bool p_debug) {
	generator(p_module, p_factory, p_base, p_yields, p_awaits, p_source, p_pull_task, p_close_task, p_debug);
}

} // namespace ir
} // namespace kas3
