#include "parallel_batches.h"

#include "async_protocol.h"
#include "interpreter.h"
#include "jobs.h"

#include <algorithm>

namespace kas3::vm {

struct ParallelBatches::Batch {
	Interpreter &vm;
	Object *task;
	ParallelSnapshot snapshot;
	std::vector<Object *> children;
	uint32_t remaining = 0;
	Batch(Interpreter &p_vm, Object *p_task, const ParallelCapture &p_env, uint32_t p_count, uint32_t p_function) :
			vm(p_vm), task(p_task), snapshot(p_vm.heap(), p_env, p_count, p_vm.worker_module().functions[p_function]) { retain(task); }
	~Batch() {
		for (auto *child : children) vm.release_object(child);
		vm.release_object(task);
	}
};

ParallelBatches::ParallelBatches(Jobs &p_jobs, Interpreter &p_vm) : jobs_(p_jobs), vm_(p_vm) {}
ParallelBatches::~ParallelBatches() = default;

bool ParallelBatches::start(Object *p_task, Object *p_body, uint32_t p_count, size_t p_lanes) {
	const auto function = own_field(p_body, ir::FUNCTION_INDEX).u;
	const auto env = capture_environment(vm_.module(), static_cast<Object *>(own_field(p_body, ir::FUNCTION_FIRST).p));
	auto batch = std::make_unique<Batch>(vm_, p_task, env, p_count, function);
	const uint32_t lanes = static_cast<uint32_t>(std::max<size_t>(1, p_lanes));
	// Limit one owner-side iteration when no background executor is available; bound the number
	// of pending descriptors even for the largest legal int count.
	const uint32_t chunk = p_lanes ? (p_count + lanes - 1) / lanes : std::max(512u, (p_count + 4095u) / 4096u);
	std::vector<WorkerBytes> packets;
	for (uint32_t from = 0; from < p_count; from += chunk) {
		auto *child = vm_.heap().allocate_object(p_task->klass);
		if (!child) {
			for (auto *previous : batch->children) parts_.erase(previous);
			return false;
		}
		const uint32_t size = std::min(chunk, p_count - from);
		parts_.emplace(child, Part{ batch.get(), from, size });
		batch->children.push_back(child);
		packets.push_back(batch->snapshot.packet(function, from, size));
	}
	batch->remaining = static_cast<uint32_t>(packets.size());
	auto children = batch->children;
	// An immediate failed submission can release the batch. Keep each child's identity through enqueueing.
	for (auto *child : children) retain(child);
	batches_[p_task] = std::move(batch);
	for (size_t i = 0; i < children.size(); ++i) {
		if (parts_.count(children[i])) jobs_.post(children[i], std::move(packets[i]));
		vm_.release_object(children[i]);
	}
	return true;
}

void ParallelBatches::end(Object *p_task, bool p_cancel) {
	auto found = batches_.find(p_task);
	if (found == batches_.end()) return;
	auto batch = std::move(found->second);
	batches_.erase(found);
	for (auto *child : batch->children) {
		if (parts_.erase(child) && p_cancel) vm_.cancel_task(child);
	}
}

bool ParallelBatches::finish(Object *p_child, WorkerReply &p_reply) {
	auto found = parts_.find(p_child);
	if (found == parts_.end()) return false;
	const auto part = found->second;
	parts_.erase(found);
	auto &batch = *part.batch;
	if (p_reply.error.empty() && !batch.snapshot.accept(p_reply.value, part.begin, part.count))
		p_reply.error = "Invalid parallel range result.";
	if (p_reply.error.empty() && --batch.remaining) return true;
	if (p_reply.error.empty() && !batch.snapshot.commit())
		p_reply.error = "A parallel output vector was resized or edited before the task completed.";
	Object *task = batch.task;
	retain(task);
	end(task, !p_reply.error.empty());
	jobs_.settle(task, p_reply, false);
	vm_.release_object(task);
	return true;
}

void ParallelBatches::cancel(Object *p_task) { end(p_task, true); }
void ParallelBatches::cancel_all() {
	while (!batches_.empty()) {
		auto *task = batches_.begin()->first;
		vm_.cancel_task(task);
		end(task, true);
	}
}

} // namespace kas3::vm
