#include "worker_session.h"

#include "interpreter.h"
#include "parallel_range.h"
#include "reload.h"
#include "worker_wire.h"
#include "worker_engine.h"

#include <cstring>

namespace kas3 {
namespace vm {

struct WorkerSession::State final : Output {
	WorkerImage image; // Outlives both executors, including generated code in their destructors.
	const ir::Module &module;
	uint32_t timeout;
	const std::atomic<bool> *shutdown;
	std::shared_ptr<NoEngine> engine;
	Host host;
	std::unique_ptr<Interpreter> interpreted;
	std::unique_ptr<NativeJob> native;
	Interpreter *handler_vm = nullptr;
	Object *handler = nullptr;
	uint32_t method = ir::NONE;
	uint64_t request = 0; // A pooled VM serves more than one source-level activation.
	bool jobs = false;
	bool ready = false;
	std::string error_text;
	std::vector<Slot> arguments; // One non-reentrant job executes on this worker at a time.

	State(const ir::Module &p_module, uint32_t p_timeout, const std::atomic<bool> *p_shutdown, WorkerImage p_image,
			std::shared_ptr<NoEngine> p_engine) :
			image(std::move(p_image)), module(p_module), timeout(p_timeout ? p_timeout : Interpreter::FLASH_TIME_LIMIT),
			shutdown(p_shutdown), engine(std::move(p_engine)), host(engine ? Host(*this, *engine, *engine) : Host(*this)) {}
	~State() override {
		if (handler) handler_vm->release_object(handler);
	}
	Interpreter *machine(WorkerCode p_code = {}) {
		if (p_code.open) {
			if (!native) native = p_code.open(p_code.program, module, host, timeout, shutdown);
			if (native) return &native->machine();
		}
		if (!interpreted) {
			interpreted = std::make_unique<Interpreter>(module, host);
			interpreted->set_time_limit(timeout);
			if (image.debugger && shutdown) image.debugger->attach(*interpreted, *shutdown, request);
			ready = interpreted->start_isolated(shutdown);
		}
		return ready ? interpreted.get() : nullptr;
	}
	void print(std::string_view p_text) override { StandaloneOutput{}.print(p_text); }
	void error(std::string_view p_text) override { error_text = p_text; }
};

WorkerSession::WorkerSession(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms,
		const std::atomic<bool> *p_shutdown, WorkerCode p_code, WorkerImage p_image) :
		state_(std::make_unique<State>(p_module, p_timeout_ms, p_shutdown, std::move(p_image), make_worker_engine())) {
	State &state = *state_;
	if (p_handler == ir::NONE) {
		state.jobs = true;
		return;
	}
	if (p_handler < p_module.classes.size() && p_module.classes[p_handler].native_base.empty()) {
		if (Interpreter *vm = state.machine(p_code)) {
			state.handler_vm = vm;
			state.method = vm->find_method(p_handler, "onMessage");
			if (state.method < p_module.functions.size() && p_module.functions[state.method].parameters == 2) state.handler = vm->construct(p_handler);
		}
	}
	if (!state.handler && state.error_text.empty()) state.error_text = "Could not construct the worker's onMessage handler.";
}

WorkerSession::~WorkerSession() = default;

void WorkerSession::reload(WorkerImage p_image, uint32_t p_handler) {
	// Runs on the mailbox thread between messages. A failed migration keeps its last good state
	// for a later edit and gives each subsequent accepted request an explicit failure.
	const auto &module = *p_image.module;
	State &old = *state_;
	auto fresh = std::make_unique<State>(module, old.timeout, old.shutdown, std::move(p_image), old.engine);
	fresh->handler_vm = fresh->machine(fresh->image.handler);
	if (fresh->handler_vm && p_handler < module.classes.size()) {
		fresh->method = fresh->handler_vm->find_method(p_handler, "onMessage");
		if (fresh->method != ir::NONE) {
			if (old.handler) {
				Reload move(*old.handler_vm, *fresh->handler_vm);
				fresh->handler = move.object(old.handler);
				move.globals(ir::static_changes(old.module, module));
				if (!move.missing().empty()) {
					reload_error_ = "Cannot reload the worker: its live state needs " + move.missing() + ".";
					return;
				}
			} else {
				fresh->handler = fresh->handler_vm->construct(p_handler);
			}
		}
	}
	if (!fresh->handler || !fresh->error_text.empty()) {
		reload_error_ = fresh->error_text.empty() ? "Cannot reload the worker's onMessage handler." : fresh->error_text;
		return;
	}
	reload_error_.clear();
	state_ = std::move(fresh);
}

WorkerReply WorkerSession::execute(uint32_t p_id, const WorkerBytes &p_value) {
	State &state = *state_;
	if (state.image.debugger) ++state.request;
	WorkerReply reply;
	reply.id = p_id;
	if (!reload_error_.empty()) { reply.error = reload_error_; return reply; }
	if (state.jobs) {
		auto *machine = state.machine(p_value.code);
		if (!machine) {
			reply.error = state.error_text.empty() ? "Could not start the isolated job." : state.error_text;
			return reply;
		}
		if (is_parallel_packet(p_value)) return execute_parallel_range(*machine, p_id, p_value, state.shutdown, state.error_text);
		auto &arguments = state.arguments;
		const auto &scalar = p_value.scalar;
		uint32_t job = scalar.job;
		const bool compact = job != ir::NONE;
		const auto &module = machine->module();
		if (!(compact ? valid_job_scalar(module, scalar) : read_job_arguments(machine->heap(), p_value, job, arguments))) {
			reply.error = "The worker could not read the arguments of the job.";
			return reply;
		}
		const size_t count = compact ? static_cast<size_t>(scalar.kind != ir::Kind::Void) : arguments.size();
		const auto &callee = module.functions[job];
		state.error_text.clear();
		Slot result;
		result.bits = 0;
		const bool called = machine->call_function(job, compact ? &scalar.value : arguments.data(), count, &result);
		for (size_t i = 0; i < arguments.size(); ++i) machine->discard(callee.registers[i], arguments[i]);
		arguments.clear();
		if (!called) {
			reply.error = state.error_text.empty() ? "The worker job failed." : state.error_text;
		} else if (p_value.result != WorkerBytes::Result::Copy && worker_scalar(callee.result)) {
			reply.value.scalar.kind = callee.result;
			reply.value.scalar.value.bits = 0;
			std::memcpy(&reply.value.scalar.value, &result, worker_scalar_size(callee.result));
		} else if (callee.result != ir::Kind::Void) {
			if (callee.result == ir::Kind::Obj && p_value.result != WorkerBytes::Result::Copy) {
				reply.owned = WorkerGraph::take(machine->heap(), static_cast<Object *>(result.p), p_value.result == WorkerBytes::Result::Plain);
			}
			if (!reply.owned) {
				if (!write_worker_value(machine->module(), callee.result, result, reply.value, &machine->heap().handles, true)) reply.error = "Cannot transfer the job result.";
				machine->discard(callee.result, result);
			}
		}
		machine->collect_step(10000);
		return reply;
	}
	if (!state.handler) {
		reply.error = state.error_text;
		return reply;
	}
	auto &vm = *state.handler_vm;
	const auto &function = vm.module().functions[state.method];
	const auto &parameters = function.parameter_classes;
	Slot args[2], result;
	args[0].p = state.handler;
	args[1].bits = result.bits = 0;
	if (!read_worker_value(vm.heap(), function.registers[1], p_value, args[1], parameters.size() > 1 ? parameters[1] : ir::NONE,
			function.engine_types.size() > 1 ? function.engine_types[1] : std::string_view())) {
		reply.error = "The worker could not read the posted message.";
		return reply;
	}
	state.error_text.clear();
	if (vm.call_function(state.method, args, 2, &result)) {
		if (!write_worker_value(vm.module(), function.result, result, reply.value, &vm.heap().handles)) {
			reply.error = "The worker returned a value that cannot cross threads.";
		}
		vm.discard(function.result, result);
	} else {
		reply.error = state.error_text.empty() ? "The worker's onMessage call failed." : state.error_text;
	}
	vm.discard(function.registers[1], args[1]);
	vm.collect_step(10000);
	return reply;
}

} // namespace vm
} // namespace kas3
