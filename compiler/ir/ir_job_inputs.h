// A numeric vector job input can give up its places if every reference becomes unobservable here.
#pragma once

#include "ir_module.h"

namespace kas3::ir {

// Consider the first declared numeric-vector argument. Everything else retains ordinary snapshot semantics.
inline uint32_t numeric_job_argument(const Module &p_module, uint32_t p_job, size_t p_given) {
	if (p_job >= p_module.functions.size()) return NONE;
	const auto &params = p_module.functions[p_job].parameter_classes;
	for (size_t i = 0; i < p_given && i < params.size(); ++i) {
		if (params[i] >= p_module.classes.size()) continue;
		const auto &type = p_module.classes[params[i]];
		if (type.element != Kind::Void && !is_held(type.element) && !type.fixed_array()) return static_cast<uint32_t>(i);
	}
	return NONE;
}

// Include writes and unreachable branches conservatively. A handler or a jump back across the submission
// can revisit an earlier use. Debuggers keep every source local visible and always take the copying path.
inline std::vector<bool> after_job(const Function &p_function, size_t p_pc) {
	if (!p_function.handlers.empty()) return {};
	std::vector<bool> used(p_function.registers.size());
	for (size_t i = p_pc + 1; i < p_function.code.size(); ++i) {
		const auto &in = p_function.code[i];
		const auto shape = op_shape(in.op);
		const uint32_t values[] = { in.a, in.b, in.c };
		for (size_t n = 0; n < 3; ++n) {
			const auto value = values[n];
			if (shape[n] == 'L' && value <= p_pc) return {};
			if ((shape[n] == 'R' || shape[n] == 'r') && value != NONE) used[value] = true;
			if (shape[n] == 'A') for (auto reg : p_function.argument_lists[value]) used[reg] = true;
		}
	}
	return used;
}

} // namespace kas3::ir
