#include "worker_session.h"

#include "interpreter.h"
#include "worker_values.h"
#include "worker_engine.h"

namespace kas3 {
namespace vm {

struct WorkerSession::State final : Output {
	std::unique_ptr<NoEngine> engine;
	Interpreter vm;
	Object *handler = nullptr;
	uint32_t method = ir::NONE;
	bool jobs = false;
	std::string error_text;

	explicit State(const ir::Module &p_module) : engine(make_worker_engine()), vm(p_module,
			engine ? Host(*this, *engine, *engine) : Host(*this)) {}
	~State() override {
		if (handler) vm.release_object(handler);
	}
	void print(std::string_view p_text) override { StandaloneOutput{}.print(p_text); }
	void error(std::string_view p_text) override { error_text = p_text; }
};

WorkerSession::WorkerSession(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms,
		const std::atomic<bool> *p_shutdown) :
		state_(std::make_unique<State>(p_module)) {
	State &state = *state_;
	state.vm.set_time_limit(p_timeout_ms ? p_timeout_ms : Interpreter::FLASH_TIME_LIMIT);
	if (p_handler == ir::NONE) {
		state.jobs = state.vm.start_isolated(p_shutdown);
		return;
	}
	if (p_handler < p_module.classes.size() && p_module.classes[p_handler].native_base.empty()) {
		state.method = state.vm.find_method(p_handler, "onMessage");
		if (state.method < p_module.functions.size() && p_module.functions[state.method].parameters == 2 && state.vm.start_isolated(p_shutdown)) {
			state.handler = state.vm.construct(p_handler);
		}
	}
	if (!state.handler && state.error_text.empty()) state.error_text = "Could not construct the worker's onMessage handler.";
}

WorkerSession::~WorkerSession() = default;

WorkerReply WorkerSession::execute(uint32_t p_id, const WorkerBytes &p_value) {
	State &state = *state_;
	WorkerReply reply;
	reply.id = p_id;
	if (state.jobs) {
		uint32_t job;
		std::vector<Slot> arguments;
		if (!read_job_arguments(state.vm.heap(), p_value, job, arguments)) {
			reply.error = "The worker could not read the arguments of the job.";
			return reply;
		}
		const auto &callee = state.vm.module().functions[job];
		state.error_text.clear();
		Slot result;
		result.bits = 0;
		const bool called = state.vm.call_function(job, arguments.data(), arguments.size(), &result);
		for (size_t i = 0; i < arguments.size(); ++i) state.vm.discard(callee.registers[i], arguments[i]);
		if (!called) {
			reply.error = state.error_text.empty() ? "The worker job failed." : state.error_text;
		} else if (callee.result != ir::Kind::Void) {
			if (callee.result == ir::Kind::Obj && p_value.result != WorkerBytes::Result::Copy) {
				reply.owned = WorkerGraph::take(state.vm.heap(), static_cast<Object *>(result.p), p_value.result == WorkerBytes::Result::Plain);
			}
			if (!reply.owned) {
				if (!write_worker_value(state.vm.module(), callee.result, result, reply.value, &state.vm.heap().handles, true)) reply.error = "Cannot transfer the job result.";
				state.vm.discard(callee.result, result);
			}
		}
		state.vm.collect_step(10000);
		return reply;
	}
	if (!state.handler) {
		reply.error = state.error_text;
		return reply;
	}
	const auto &function = state.vm.module().functions[state.method];
	const auto &parameters = function.parameter_classes;
	Slot args[2], result;
	args[0].p = state.handler;
	args[1].bits = result.bits = 0;
	if (!read_worker_value(state.vm.heap(), function.registers[1], p_value, args[1], parameters.size() > 1 ? parameters[1] : ir::NONE,
			function.engine_types.size() > 1 ? function.engine_types[1] : std::string_view())) {
		reply.error = "The worker could not read the posted message.";
		return reply;
	}
	state.error_text.clear();
	if (state.vm.call_function(state.method, args, 2, &result)) {
		if (!write_worker_value(state.vm.module(), function.result, result, reply.value, &state.vm.heap().handles)) {
			reply.error = "The worker returned a value that cannot cross threads.";
		}
		state.vm.discard(function.result, result);
	} else {
		reply.error = state.error_text.empty() ? "The worker's onMessage call failed." : state.error_text;
	}
	state.vm.discard(function.registers[1], args[1]);
	state.vm.collect_step(10000);
	return reply;
}

} // namespace vm
} // namespace kas3
