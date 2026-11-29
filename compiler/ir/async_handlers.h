// Compiler-generated catches that turn an exception into a failed Task preserve its original throw site.
#pragma once

#include "ir_module.h"

namespace kas3 {
namespace ir {

inline bool task_failure_handler(const Function &p_function, const Handler &p_handler) {
	const size_t target = p_handler.target;
	if (target >= p_function.code.size()) return false;
	const auto &first = p_function.code[target];
	if (first.op == Op::TaskFail) return first.b == p_handler.reg;
	if (first.op != Op::New || target + 1 >= p_function.code.size()) return false;
	const auto &fail = p_function.code[target + 1];
	return fail.op == Op::TaskFail && fail.a == first.a && fail.b == p_handler.reg;
}

} // namespace ir
} // namespace kas3
