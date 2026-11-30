// Lifetime-bearing state of one interpreter's concurrency runtime. Each service is created on first use.
#pragma once

#include "worker_code.h"

#include <atomic>
#include <cstdint>
#include <memory>

namespace kas3::ir {
struct Module;
}

namespace kas3::vm {

class Workers;
class Jobs;
class ParallelLoop;
class TaskScheduler;

class ConcurrencyState {
protected:
	ConcurrencyState();
	~ConcurrencyState();
	std::unique_ptr<Workers> workers_;
	std::unique_ptr<Jobs> jobs_;
	std::unique_ptr<ParallelLoop> parallel_;
	std::unique_ptr<TaskScheduler> tasks_;
	const ir::Module *worker_module_ = nullptr;
	WorkerImage worker_image_;
	const std::atomic<bool> *shutdown_ = nullptr;
	double last_task_tick_ = 0;
	int32_t parallel_index_ = -1;
	int32_t parallel_offset_ = 0;
	bool isolated_ = false;
};

} // namespace kas3::vm
