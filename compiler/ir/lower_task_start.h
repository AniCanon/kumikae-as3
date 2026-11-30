// Entry for a statically bound, directly awaited call. Stack locals become Task fields on promotion.
#pragma once

#include "lower_sequence_live.h"

namespace kas3::ir {

struct TaskStart {
	bool immediate_return = false;
	bool result_may_be_task = false;
	std::vector<bool> reachable;
	std::vector<std::pair<uint32_t, uint32_t>> ready_checks;
	std::vector<uint32_t> entries;
	std::vector<uint32_t> scoped_checks;
};

TaskStart task_promotion_points(const Function &p_original, bool p_owned);

Function task_start(const Function &p_original, const Class &p_frame, uint32_t p_class, uint32_t p_resume,
		uint32_t p_first_state, const TaskStart &p_plan, const SequenceSpills &p_spills, uint32_t p_source_function, bool p_exposed = false);

} // namespace kas3::ir
