// Original script source and the trace reported when a failed task loses its last observer.
#pragma once

#include <cstdint>
#include <string>

namespace kas3::vm {

struct AsyncFailure {
	std::string trace;
	std::string function;
	std::string file;
	int32_t line = 0;
};

} // namespace kas3::vm
