#include "interpreter.h"
#include "workers.h"

namespace kas3 {
namespace vm {

bool Interpreter::start_isolated(const std::atomic<bool> *p_shutdown) {
	isolated_ = true;
	shutdown_ = p_shutdown;
	return start();
}

bool Interpreter::worker_global(uint32_t p_index) {
	const auto &global = module_.globals[p_index];
	if (global.is_const && (!ir::is_held(global.kind) || global.kind == ir::Kind::Str)) return true;
	raise(module_.error_class, "Worker code can only access plain static constants: " + global.name);
	return false;
}

void Interpreter::stop_workers() {
	workers_.reset();
}

bool Interpreter::has_workers() const {
	return workers_ && !workers_->empty();
}

void Interpreter::drain_workers() {
	if (workers_) workers_->drain();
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
