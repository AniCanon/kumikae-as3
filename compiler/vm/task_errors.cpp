#include "interpreter.h"
#include "async_debug.h"
#include "task_scheduler.h"

namespace kas3 {
namespace vm {

void TaskScheduler::remember_failure(Object *p_task, Slot p_value) {
	std::string message;
	if (any::tag(p_value) == AnyTag::Object) {
		auto *error = static_cast<Object *>(any::pointer(p_value));
		if (vm_.module_.classes[error->klass].name == "Cancelled") return;
		if (vm_.is_class(error, vm_.module_.error_class)) {
			auto *stack = static_cast<Str *>(own_field(error, ir::ERROR_STACK).p);
			auto &failures = vm_.heap_.task_failures;
			const auto *awaited = failures ? failures->trace(p_task, error) : nullptr;
			message = awaited ? *awaited : stack ? std::string(stack->view()) : vm_.error_heading(error);
		} else {
			message = vm_.module_.classes[error->klass].name;
		}
	} else {
		message = any::text(p_value).value_or("An asynchronous operation failed.");
	}
	if (message.find("\n") == std::string::npos && !vm_.frames_.empty()) {
		const auto &type = vm_.module().classes[p_task->klass];
		if (type.name.compare(0, 6, "$task:") == 0) message += "\n\tat " + AsyncDebug(vm_).site(p_task, AsyncDebug(vm_).line());
		else message += "\n" + vm_.site(vm_.frames_.back());
	}
	auto &failures = vm_.heap_.task_failures;
	if (!failures) failures = std::make_unique<TaskFailures>(vm_.host_.output);
	failures->pending.emplace(p_task, std::move(message));
}

void TaskScheduler::observed(Object *p_task) {
	if (vm_.heap_.task_failures) vm_.heap_.task_failures->pending.erase(p_task);
}

} // namespace vm
} // namespace kas3
