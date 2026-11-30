// A parallel closure snapshots scalars. Only the numeric storage and atomic cells cross the boundary.
#pragma once

#include "atomic_cell.h"
#include "heap.h"

namespace kas3 {
namespace vm {

struct ParallelCapture {
	uint32_t klass = ir::NONE;
	Slot scalar;
	Vector *vector = nullptr; // Borrowed only while the owner snapshots its capture.
	void *places = nullptr;
	uint32_t length = 0;
	AtomicCell atomic;
	std::vector<ParallelCapture> fields;
	ParallelCapture() { scalar.bits = 0; }
};

ParallelCapture capture_environment(const ir::Module &p_module, Object *p_environment);
Object *restore_environment(Heap &p_heap, const ParallelCapture &p_capture);

} // namespace vm
} // namespace kas3
