#include "interpreter.h"
#include "workers.h"
#include "jobs.h"
#include "worker_values.h"
#include "ir_job_inputs.h"
#include "task_scheduler.h"
#include "async_protocol.h"

namespace kas3 {
namespace vm {

bool Interpreter::start_isolated(const std::atomic<bool> *p_shutdown) {
	isolated_ = true;
	shutdown_ = p_shutdown;
	return start();
}

bool Interpreter::worker_global(uint32_t p_index) {
	const auto &global = module_.globals[p_index];
	if (global.worker_constant()) return true;
	raise(module_.error_class, "Worker code can only access plain static constants: " + global.name);
	return false;
}

void Interpreter::stop_workers() {
	jobs_.reset();
	workers_.reset();
}

bool Interpreter::has_open_mailboxes() const {
	return workers_ && !workers_->empty();
}

void Interpreter::cancel_jobs_for_reload() {
	if (!has_jobs()) return;
	jobs_->cancel_all();
	jobs_.reset(); // Interrupt and join executors before swapping code. Deliver cancellations in the new VM.
}

void Interpreter::drain_workers() {
	if (workers_) workers_->drain();
	if (jobs_) jobs_->drain();
}

bool Interpreter::has_jobs() const {
	return jobs_ && jobs_->busy();
}

bool Interpreter::wants_job_result(Object *p_task) const {
	return own_field(p_task, ir::async_protocol::STATUS).i == ir::async_protocol::PENDING &&
			(!tasks_ || !tasks_->cancellation_requested(p_task));
}

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
namespace {

Vector *last_vector_input(const ir::Module &p_module, const ir::Function &p_function, size_t p_pc, const Slot *p_regs, bool p_native) {
	const auto &in = p_function.code[p_pc];
	const auto &list = p_function.argument_lists[in.c];
	const auto arg = ir::numeric_job_argument(p_module, in.b, list.size());
	if (arg == ir::NONE || p_function.registers[list[arg]] != ir::Kind::Obj) return nullptr;
	auto *vector = static_cast<Vector *>(p_regs[list[arg]].p);
	if (!vector || vector->klass != p_module.functions[in.b].parameter_classes[arg] || vector->length < 1024 || vector->inline_places) return nullptr;
	if (p_native) return in.op == ir::Op::TaskRunTake ? vector : nullptr;
	const auto used = ir::after_job(p_function, p_pc);
	if (used.empty() || used[list[arg]]) return nullptr;
	int64_t dead = 0;
	for (size_t n = 0; n < used.size(); ++n) {
		if (!used[n] && p_function.registers[n] == ir::Kind::Obj && p_regs[n].p == vector) ++dead;
	}
	return dead == vector->references ? vector : nullptr;
}

} // namespace
#endif

void Interpreter::run_job(const ir::Function &p_function, const ir::Instruction &p_in) {
	if (isolated_) {
		raise(module_.error_class, "A worker cannot start another job.");
		return;
	}
	const Slot *regs = stack_.data() + frames_.back().base;
	auto *task = static_cast<Object *>(regs[p_in.a].p);
	if (!task || task->klass >= module_.classes.size() || module_.classes[task->klass].fields.size() <= ir::async_protocol::ERROR ||
			module_.classes[task->klass].fields[0].name != "$status") {
		raise(module_.type_error_class, "Task.run requires a task result.");
		return;
	}
	std::vector<Slot> values;
	const auto &args = p_function.argument_lists[p_in.c];
	values.reserve(args.size());
	for (auto reg : args) values.push_back(regs[reg]);
	WorkerBytes bytes;
	Vector *last_use = nullptr;
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
	if (!hook_) last_use = last_vector_input(worker_module(), p_function, frames_.back().pc - 1, regs, native_ != nullptr);
#endif
	if (!write_job_arguments(module_, p_in.b, values.data(), values.size(), bytes, &heap_.handles, last_use)) {
		raise(module_.type_error_class, "Cannot copy the arguments to Task.run.");
		return;
	}
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
	if (native_) bytes.code = native_->worker_code(p_in.b);
	bytes.result = heap_.constructions ? WorkerBytes::Result::Containers : WorkerBytes::Result::Plain;
#endif
	if (!jobs_) jobs_ = std::make_unique<Jobs>(*this);
	jobs_->post(task, std::move(bytes));
}

void Interpreter::worker_op(const ir::Function &p_function, const ir::Instruction &p_in) {
	Slot *registers = stack_.data() + frames_.back().base;
	Object *handle = static_cast<Object *>(registers[p_in.op == ir::Op::WorkerPost ? p_in.b : p_in.a].p);
	if (!handle) {
		raise_null();
		return;
	}
	switch (p_in.op) {
		case ir::Op::WorkerOpen: {
			if (isolated_) {
				raise(module_.error_class, "A worker cannot start another worker.");
				return;
			}
			const auto &list = p_function.argument_lists[p_in.c];
			if (!workers_) workers_ = std::make_unique<Workers>(*this);
			if (list.size() != 2 || !workers_->open(handle, p_in.b, static_cast<Object *>(registers[list[0]].p),
					static_cast<Object *>(registers[list[1]].p))) {
				raise(module_.type_error_class, "Cannot start the worker with this handler and callbacks.");
			}
			break;
		}
		case ir::Op::WorkerPost: {
			uint32_t id = workers_ ? workers_->post(handle, p_function.registers[p_in.c], registers[p_in.c]) : 0;
			if (id) registers[p_in.a].u = id;
			else raise(module_.error_class, "Cannot post to a closed worker or copy this message.");
			break;
		}
		case ir::Op::WorkerDrain:
			if (workers_) workers_->drain(handle);
			break;
		default:
			if (workers_) workers_->close(handle);
			break;
	}
}

} // namespace vm
} // namespace kas3
