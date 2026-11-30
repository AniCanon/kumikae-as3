// A native job's result between release by the worker and adoption by the receiving heap.
#pragma once

#include "ir_module.h"
#include "runtime.h"
#include <memory>
#include <vector>

namespace kas3::vm {

class Heap;
struct Wide;
struct WorkerGraphScan;

class WorkerGraph {
	friend struct WorkerGraphScan;
	enum class Storage { Object, Vector, Table };
	struct Block {
		Object *object;
		Storage storage;
		size_t slots;
	};
	std::vector<Block> blocks_;
	std::vector<Str *> strings_;
	std::vector<Wide *> wide_;

public:
	// On success, consumes the caller's root reference. On refusal, the original graph is intact.
	static std::unique_ptr<WorkerGraph> take(Heap &p_source, Object *p_root, bool p_plain_objects);
	// Passes the original root and its aliases to the receiver. Discarding a packet frees the entire graph.
	bool adopt(Heap &p_receiver, uint32_t p_expected, Slot &r_root);
	~WorkerGraph();
};

} // namespace kas3::vm
