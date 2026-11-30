// A checked straight-line numeric callback can run a block of independent indices at once. All other
// callbacks, including those that may throw or access a short view, retain ordinary VM semantics.
#pragma once

#include "parallel_capture.h"

#include <optional>

namespace kas3::vm {

class ParallelNumbers {
	enum class Action { Index, Constant, Read, Store, Add, Subtract, Multiply, Divide, Negate };
	struct Step {
		Action action;
		uint32_t left = 0;
		uint32_t right = 0;
		double constant = 0;
		Slot *places = nullptr;
	};
	std::vector<Step> steps_;

public:
	static std::optional<ParallelNumbers> prepare(const ir::Module &p_module, const ir::Function &p_function,
			const ParallelCapture &p_environment, uint32_t p_count);
	void run(uint32_t p_begin, uint32_t p_end, uint32_t p_origin = 0) const;
};

} // namespace kas3::vm
