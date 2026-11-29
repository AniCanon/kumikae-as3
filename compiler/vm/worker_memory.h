// An isolated VM can run on different pool threads over its lifetime. Its live allocation counts travel with it.
#pragma once

#include <cstddef>

namespace kas3::vm {

class WorkerMemory {
	size_t objects_ = 0;
	size_t strings_ = 0;
	void swap_current();

public:
	class Scope {
		WorkerMemory &memory_;

	public:
		explicit Scope(WorkerMemory &p_memory) : memory_(p_memory) { memory_.swap_current(); }
		~Scope() { memory_.swap_current(); }
		Scope(const Scope &) = delete;
		Scope &operator=(const Scope &) = delete;
	};
};

} // namespace kas3::vm
