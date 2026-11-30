// The optional dedicated Web debugger installs this hook on one interpreter. Its fast path
// needs no Wasm-to-JavaScript calls between active source sites and periodic clock checks.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kas3::vm {
class Interpreter;

class WebDebugHook {
	const uint64_t *request_ = nullptr;
	uint64_t observed_request_ = 0;
	uint64_t stepped_request_ = 0;
	std::vector<std::vector<uint8_t>> sites_;
	uint32_t visits_ = 0;
	int revision_ = 0;
	int step_ = 0;
	std::size_t depth_ = 0;
	double next_poll_ = 0;

	bool poll_due() const;
	void index(Interpreter &p_vm, int p_revision);
	bool statement(Interpreter &p_vm);

public:
	void attach(Interpreter &p_vm, const uint64_t &p_request);
	bool visit(uint32_t p_function, uint32_t p_pc) {
		if (step_ || *request_ != observed_request_ || ((++visits_ & 1023) == 0 && poll_due())) return true;
		return !sites_.empty() && !sites_[p_function].empty() && sites_[p_function][p_pc];
	}
};
}
