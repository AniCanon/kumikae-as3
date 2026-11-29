// The game thread waits for the range to finish. Workers see scalar copies and disjoint numeric indices.
#pragma once

#include "parallel_capture.h"

namespace kas3 {
namespace vm {

class ParallelLoop {
public:
	ParallelLoop(const ir::Module &p_module, uint32_t p_timeout);
	~ParallelLoop();
	std::string run(uint32_t p_function, int32_t p_count, const ParallelCapture &p_environment);

private:
	struct Team;
	std::unique_ptr<Team> team_;
};

} // namespace vm
} // namespace kas3
