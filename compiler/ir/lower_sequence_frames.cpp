#include "lower_sequence_frames.h"
#include "lower_sequence_live.h"

#include <algorithm>
#include <map>

namespace kas3 {
namespace ir {

namespace {

// The first field comes from Sequence.<T>. A fresh frame has state zero; positive states name yields.
// An active or exhausted frame has state -1 so a reentrant caller cannot enter the same continuation.
constexpr uint32_t CURRENT = 0;
constexpr uint32_t STATE = 1;
constexpr uint32_t SAVED = 2;
constexpr uint32_t OFFSET = 2; // step(frame, closing) has the source registers after its two parameters.

struct Code {
	Function &fn;
	uint32_t position;
	uint32_t reg(Kind p_kind) {
		fn.registers.push_back(p_kind);
		return static_cast<uint32_t>(fn.registers.size() - 1);
	}
	uint32_t pc() const { return static_cast<uint32_t>(fn.code.size()); }
	uint32_t emit(Op p_op, uint32_t p_a = 0, uint32_t p_b = 0, uint32_t p_c = 0) {
		fn.code.push_back({ p_op, p_a, p_b, p_c, position });
		return pc() - 1;
	}
};

uint32_t shifted(char p_shape, uint32_t p_value) {
	if (p_shape == 'R' || (p_shape == 'r' && p_value != NONE)) {
		return p_value + OFFSET;
	}
	return p_shape == 'L' ? p_value + 1 : p_value; // The entry jump precedes the source code.
}

void copy_body(Function &r_step, const Function &p_source) {
	r_step.registers.insert(r_step.registers.end(), p_source.registers.begin(), p_source.registers.end());
	r_step.engine_types.resize(OFFSET);
	r_step.engine_types.insert(r_step.engine_types.end(), p_source.engine_types.begin(), p_source.engine_types.end());
	r_step.argument_lists = p_source.argument_lists;
	for (auto &list : r_step.argument_lists) {
		for (uint32_t &reg : list) {
			reg += OFFSET;
		}
	}
	for (const Local &l : p_source.locals) {
		r_step.locals.push_back({ l.name, l.reg + OFFSET });
	}
	for (Handler h : p_source.handlers) {
		h.start++;
		h.end++;
		h.target++;
		h.reg += OFFSET;
		r_step.handlers.push_back(h);
	}
	for (const auto &[at, klass] : p_source.virtual_receivers) {
		r_step.virtual_receivers.emplace_back(at + 1, klass);
	}
	r_step.code.push_back({ Op::Jump });
	for (const Instruction &in : p_source.code) {
		const char *shape = op_shape(in.op);
		r_step.code.push_back({ in.op, shifted(shape[0], in.a), shifted(shape[1], in.b), shifted(shape[2], in.c), in.position });
		if (in.op == Op::CallVirtual && !p_source.is_static && p_source.owner != NONE && p_source.argument_lists[in.c].front() == 0) {
			r_step.virtual_receivers.emplace_back(static_cast<uint32_t>(r_step.code.size() - 1), p_source.owner);
		}
	}
}

Function factory(const Function &p_source, uint32_t p_class, const SequenceSpills &p_spills) {
	Function f = p_source;
	f.result = Kind::Obj;
	f.code.clear();
	f.argument_lists.clear();
	f.handlers.clear();
	f.virtual_receivers.clear();
	f.registers.resize(f.parameters);
	f.engine_types.resize(std::min(f.engine_types.size(), size_t(f.parameters)));
	f.locals.erase(std::remove_if(f.locals.begin(), f.locals.end(), [&](const Local &l) { return l.reg >= f.parameters; }), f.locals.end());
	Code code{ f, f.position };
	const uint32_t frame = code.reg(Kind::Obj);
	code.emit(Op::New, frame, p_class);
	for (uint32_t r : p_spills.initial) {
		if (r < f.parameters) {
			code.emit(Op::SetField, frame, p_spills.field[r], r);
		}
	}
	// Only this call knows which arguments were supplied. Evaluate default expressions on the first advance.
	for (const Instruction &in : p_source.code) {
		if ((in.op == Op::Arguments || in.op == Op::ArgMissing) && p_spills.field[in.a] != NONE) {
			const uint32_t result = code.reg(p_source.registers[in.a]);
			code.emit(in.op, result, in.b);
			code.emit(Op::SetField, frame, p_spills.field[in.a], result);
		}
	}
	code.emit(Op::Return, frame);
	return f;
}

uint32_t none_again(Code &p_code, uint32_t p_state, uint32_t p_test, uint32_t p_bool, uint32_t p_number) {
	p_code.emit(Op::ConstI32, p_test, p_number);
	p_code.emit(Op::BitXor, p_test, p_test, p_state);
	p_code.emit(Op::I32ToBool, p_bool, p_test);
	return p_code.emit(Op::JumpIf, p_bool);
}

using Yields = std::vector<std::pair<uint32_t, uint32_t>>;

void dispatch(Code &p_code, const Yields &p_yields, uint32_t p_state, uint32_t p_test, uint32_t p_bool, uint32_t p_done) {
	const uint32_t first = none_again(p_code, p_state, p_test, p_bool, 0);
	p_code.emit(Op::JumpIf, 1, p_done);
	p_code.emit(Op::Jump, 1); // First ordinary advance enters the function body.
	p_code.fn.code[first].b = p_code.pc();
	for (uint32_t i = 0; i < p_yields.size(); ++i) {
		const auto [yield, resume] = p_yields[i];
		const uint32_t next = none_again(p_code, p_state, p_test, p_bool, i + 1);
		p_code.emit(Op::JumpIf, 1, yield + 2); // Close follows the source's return through finally.
		p_code.emit(Op::Jump, resume + 1);
		p_code.fn.code[next].b = p_code.pc();
	}
	p_code.emit(Op::Jump, p_done);
}

void finish_step(Function &r_step, const Function &p_source, const Yields &p_yields, Kind p_element, const SequenceSpills &p_spills) {
	Code code{ r_step, p_source.position };
	const uint32_t state = code.reg(Kind::I32);
	const uint32_t test = code.reg(Kind::I32);
	const uint32_t result = code.reg(Kind::Bool);
	const uint32_t done = code.emit(Op::ConstBool, result, 0);
	code.emit(Op::Return, result);
	for (uint32_t i = 0; i < p_source.code.size(); ++i) {
		const Op op = p_source.code[i].op;
		if (op == Op::ReturnVoid) {
			r_step.code[i + 1] = { Op::Jump, done, 0, 0, p_source.code[i].position };
		} else if (op == Op::Arguments || op == Op::ArgMissing) {
			r_step.code[i + 1] = { Op::Jump, i + 2, 0, 0, p_source.code[i].position };
		}
	}
	for (uint32_t i = 0; i < p_yields.size(); ++i) {
		const auto [yield, resume] = p_yields[i];
		code.position = p_source.code[yield].position;
		r_step.code[yield + 1] = { Op::Jump, code.pc(), 0, 0, code.position };
		code.emit(Op::JumpIf, 1, resume + 1); // A yield reached while closing cannot suspend the cleanup.
		for (uint32_t r : p_spills.yields[i]) {
			code.emit(Op::SetField, 0, p_spills.field[r], r + OFFSET);
		}
		code.emit(Op::SetField, 0, CURRENT, p_source.code[yield].a + OFFSET);
		code.emit(Op::ConstI32, state, i + 1);
		code.emit(Op::SetField, 0, STATE, state);
		code.emit(Op::ConstBool, result, 1);
		code.emit(Op::Return, result);
	}
	code.position = p_source.position;
	r_step.code[0].a = code.pc();
	code.emit(Op::GetField, state, 0, STATE);
	const uint32_t open = none_again(code, state, test, result, NONE);
	code.emit(Op::Jump, done);
	r_step.code[open].b = code.pc();
	code.emit(Op::ConstI32, test, NONE);
	code.emit(Op::SetField, 0, STATE, test);
	// Held values live either in the running registers or in the suspended frame. On a throw or a close
	// the normal function epilogue releases the running registers, even when the sequence object survives.
	std::map<Kind, uint32_t> zero;
	const auto clear = [&](Kind kind, uint32_t slot) {
		if (is_held(kind)) {
			auto [at, fresh] = zero.emplace(kind, 0);
			if (fresh) {
				at->second = code.reg(kind);
				code.emit(kind == Kind::Any ? Op::AnyConst : Op::ConstNull, at->second);
			}
			code.emit(Op::SetField, 0, slot, at->second);
		}
	};
	clear(p_element, CURRENT);
	for (uint32_t r = 0; r < p_source.registers.size(); ++r) {
		if (p_spills.field[r] != NONE) {
			code.emit(Op::GetField, r + OFFSET, 0, p_spills.field[r]);
			clear(p_source.registers[r], p_spills.field[r]);
		}
	}
	dispatch(code, p_yields, state, test, result, done);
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

} // namespace

void make_sequence_frame(Module &p_module, uint32_t p_factory, uint32_t p_base, const Yields &p_yields, std::string_view p_source) {
	Function source = std::move(p_module.functions[p_factory]);
	// A changed suspension layout must not remap a live frame onto unrelated registers during hot reload.
	uint64_t digest = 14695981039346656037ull;
	const auto hash = [&](std::string_view text) {
		for (unsigned char byte : text) {
			digest = (digest ^ byte) * 1099511628211ull;
		}
	};
	hash(p_source);
	hash(print(p_module, source));
	const SequenceSpills spills = sequence_spills(source, p_yields, SAVED);
	for (Kind kind : source.registers) {
		hash(kind_name(kind));
	}
	Class frame;
	frame.name = "$sequence:" + source.name + "#" + std::to_string(digest);
	frame.base = p_base;
	frame.fields = p_module.classes[p_base].fields;
	frame.fields.push_back({ "$state", Kind::I32 });
	for (uint32_t r = 0; r < source.registers.size(); ++r) {
		if (spills.field[r] == NONE) {
			continue;
		}
		Field field{ "$r" + std::to_string(r), source.registers[r] };
		if (r < source.engine_types.size()) {
			field.engine_type = source.engine_types[r];
		}
		frame.fields.push_back(std::move(field));
	}
	const uint32_t index = static_cast<uint32_t>(p_module.classes.size());
	p_module.functions[p_factory] = factory(source, index, spills);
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
	copy_body(step, source);
	finish_step(step, source, p_yields, frame.fields[CURRENT].kind, spills);
	const uint32_t target = static_cast<uint32_t>(p_module.functions.size());
	frame.methods = { target + 1, target + 2 };
	p_module.functions.push_back(std::move(step));
	p_module.functions.push_back(entry(p_module.functions[target], index, target, false));
	p_module.functions.push_back(entry(p_module.functions[target], index, target, true));
	p_module.classes.push_back(std::move(frame));
}

} // namespace ir
} // namespace kas3
