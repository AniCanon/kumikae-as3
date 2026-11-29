// The last reference to a suspended iterator belongs to the scheduler until it can run close.
#pragma once

#include "ir.h"
#include "runtime.h"

#include <vector>

namespace kas3::vm {

class Interpreter;
class Heap;
class StreamBuffers;

class IteratorFinalizers {
	std::vector<uint32_t> states_; // Generated iterator class -> index of its continuation state.
	std::vector<Object *> pending_;
	bool enabled_ = true;

public:
	explicit IteratorFinalizers(const ir::Module &p_module);
	bool is_iterator(uint32_t p_class) const { return !states_.empty() && states_[p_class] != ir::NONE; }
	bool available() const { return !states_.empty(); }
	bool pending() const { return !pending_.empty(); }
	bool defer(Object *p_frame);
	void drain(Interpreter &p_vm);
	void stop(Heap &p_heap);
	StreamBuffers *owners = nullptr; // Weak PREDELETE registrations for generated streams.
};

} // namespace kas3::vm
