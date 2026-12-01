#include "lower_frame_code.h"

#include <algorithm>
#include <map>

namespace kas3 {
namespace ir {
namespace frames {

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
		r_step.locals.push_back({ l.name, l.reg + OFFSET, l.access, l.klass, l.starts_null });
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

Function factory(const Function &p_source, uint32_t p_class, const SequenceSpills &p_spills, uint32_t p_resume, bool p_owned) {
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
	if (p_owned) {
		code.emit(Op::TaskOwn, frame, 0);
	}
	if (p_resume != NONE) {
		f.argument_lists.push_back({ frame });
		code.emit(Op::Call, NONE, p_resume, 0);
	}
	code.emit(Op::Return, frame);
	return f;
}

// Heterogeneous dispatch returns either an immediate value or a real Task. Retag the leaf body or
// the ordinary factory itself so supplied-argument counts, default expressions and throws stay intact.
Function boxed_await_entry(const Function &p_function, uint32_t p_source_function, std::string p_name) {
	Function fn = p_function;
	fn.name = std::move(p_name);
	fn.is_public = false;
	fn.result = Kind::Any;
	Code code{ fn, fn.position };
	const uint32_t value = code.reg(Kind::Any);
	for (uint32_t pc = 0; pc < p_function.code.size(); ++pc) {
		const auto &in = p_function.code[pc];
		if (in.op == Op::Arguments) fn.code[pc] = { Op::SourceArguments, in.a, p_source_function, 0, in.position };
		if (in.op != Op::Return) continue;
		code.position = in.position;
		fn.code[pc] = { Op::Jump, code.pc(), 0, 0, in.position };
		code.emit(Op::ToAny, value, in.a);
		code.emit(Op::Return, value);
	}
	return fn;
}

uint32_t none_again(Code &p_code, uint32_t p_state, uint32_t p_test, uint32_t p_bool, uint32_t p_number) {
	p_code.emit(Op::ConstI32, p_test, p_number);
	p_code.emit(Op::BitXor, p_test, p_test, p_state);
	p_code.emit(Op::I32ToBool, p_bool, p_test);
	return p_code.emit(Op::JumpIf, p_bool);
}

Class layout(const Module &p_module, const Function &source, uint32_t p_base, const SequenceSpills &spills,
		std::string_view p_source, std::string_view p_prefix, std::string_view p_layout) {
	// A changed suspension layout must not remap a live frame onto unrelated registers during hot reload.
	uint64_t digest = 14695981039346656037ull;
	const auto hash = [&](std::string_view text) {
		for (unsigned char byte : text) {
			digest = (digest ^ byte) * 1099511628211ull;
		}
	};
	hash(p_source);
	hash(p_layout);
	hash(print(p_module, source));
	for (Kind kind : source.registers) {
		hash(kind_name(kind));
	}
	Class frame;
	frame.name = std::string(p_prefix) + source.name + "#" + std::to_string(digest);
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
	return frame;
}

void restore(Code &code, const Function &p_source, const SequenceSpills &p_spills, uint32_t p_current, Kind p_element) {
	std::map<Kind, uint32_t> zero;
	const auto clear = [&](Kind kind, uint32_t slot) {
		if (is_held(kind)) {
			auto [at, fresh] = zero.emplace(kind, 0);
			if (fresh) {
				at->second = code.reg(kind);
				if (is_engine(kind)) {
					// One null handle clears spills of several different engine types.
					code.fn.engine_types.resize(at->second + 1);
					code.fn.engine_types[at->second] = ANY_GODOT_TYPE;
				}
				code.emit(kind == Kind::Any ? Op::AnyConst : Op::ConstNull, at->second);
			}
			code.emit(Op::SetField, 0, slot, at->second);
		}
	};
	if (p_current != NONE) {
		clear(p_element, p_current);
	}
	for (uint32_t r = 0; r < p_source.registers.size(); ++r) {
		if (p_spills.field[r] != NONE) {
			code.emit(Op::GetField, r + OFFSET, 0, p_spills.field[r]);
			clear(p_source.registers[r], p_spills.field[r]);
		}
	}
}

} // namespace frames
} // namespace ir
} // namespace kas3
