#include "lower_calls.h"
#include "lower_expressions.h"
#include "lower_tasks.h"

namespace kas3 {
namespace ir {

uint32_t Expressions::open_worker(New *p_new) {
	const uint32_t at = p_new->offset;
	uint32_t handle_class = NONE, handler_class = NONE;
	if (p_new->arguments.count != 3 || !l_.class_index(p_new->type->symbol, &handle_class) ||
			!l_.class_index(l_.named_class(p_new->arguments[0]), &handler_class)) {
		l_.refuse(at, "opening a worker without a concrete AS3 handler class");
		return l_.default_value(Kind::Obj, at);
	}
	const uint32_t handle = l_.reg(Kind::Obj);
	l_.emit(Op::New, at, handle, handle_class);
	std::vector<uint32_t> callbacks;
	for (uint32_t i = 1; i < p_new->arguments.count; ++i) {
		const uint32_t callback = l_.expression(p_new->arguments[i], Kind::Obj);
		callbacks.push_back(l_.settled(callback, Lowerer::writer(p_new->arguments, i + 1), at));
	}
	const auto &handler = l_.module_.classes[handler_class];
	l_.worker_roots_.emplace_back(handler.constructor, handler_class);
	for (const auto &[name, slot] : handler.named_methods) {
		if (name == "onMessage") l_.worker_roots_.emplace_back(handler.methods[slot], handler_class);
	}
	l_.emit(Op::WorkerOpen, at, handle, handler_class, l_.arguments(std::move(callbacks)));
	return handle;
}

uint32_t Calls::atomic_method(Call *p_call, Member *p_member) {
	const auto at = p_call->offset;
	const auto receiver = l_.settled(l_.expression(p_member->object, Kind::Obj), Lowerer::writer(p_call->arguments), at);
	std::vector<uint32_t> args;
	call_arguments(declaration(p_member->resolved()), p_call->arguments, at, args);
	if (p_member->name == "store") {
		l_.emit(Op::AtomicStore, at, receiver, args[0]);
		return 0;
	}
	const uint32_t out = l_.reg(Kind::I32);
	if (p_member->name == "load") l_.emit(Op::AtomicLoad, at, out, receiver);
	else if (p_member->name == "add") l_.emit(Op::AtomicAdd, at, out, receiver, args[0]);
	else l_.emit(Op::AtomicCompare, at, out, receiver, l_.arguments(std::move(args)));
	return out;
}

uint32_t Calls::run_job(Call *p_call) {
	const uint32_t at = p_call->offset;
	const auto &given = p_call->arguments;
	FunctionDecl *job = given.count ? declaration(l_.callee_symbol(given[0])) : nullptr;
	const auto found = l_.functions_.find(job);
	if (!job || found == l_.functions_.end()) {
		l_.refuse(at, "submitting a job without a named AS3 function");
		return l_.default_value(Kind::Obj, at);
	}
	const auto target = found->second;
	l_.worker_roots_.emplace_back(target, l_.module_.functions[target].owner);
	std::vector<uint32_t> args;
	call_arguments(job, { given.items + 1, given.count - 1 }, at, args);
	uint32_t task = l_.reg(Kind::Obj);
	l_.emit(Op::New, at, task, Tasks(l_).base(p_call->type));
	l_.emit(Op::TaskRun, at, task, target, l_.arguments(std::move(args)));
	return task;
}

uint32_t Calls::worker_method(Call *p_call, Member *p_member) {
	const uint32_t at = p_call->offset;
	const uint32_t handle = l_.settled(l_.expression(p_member->object, Kind::Obj), Lowerer::writer(p_call->arguments), at);
	if (p_member->name == "post" && p_call->arguments.count == 1) {
		Kind input = Kind::Void;
		if (!l_.kind_of(p_member->object->type->element, &input)) {
			l_.refuse(at, "sending this worker message type");
			return l_.default_value(Kind::U32, at);
		}
		const uint32_t message = l_.expression(p_call->arguments[0], input);
		const uint32_t id = l_.reg(Kind::U32);
		l_.emit(Op::NullCheck, at, handle);
		l_.emit(Op::WorkerPost, at, id, handle, message);
		return id;
	}
	l_.emit(Op::NullCheck, at, handle);
	l_.emit(p_member->name == "close" ? Op::WorkerClose : Op::WorkerDrain, at, handle);
	return 0;
}

} // namespace ir
} // namespace kas3
