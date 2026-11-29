#include "task_scheduler.h"

#include "async_protocol.h"
#include "interpreter.h"

namespace kas3::vm {

void TaskScheduler::child(Object *p_scope, Object *p_task) {
	if (!p_task || p_scope == p_task || own_field(p_task, ir::async_protocol::STATUS).i != ir::async_protocol::PENDING) return;
	if (parents_.emplace(p_task, p_scope).second) {
		retain(p_task);
		children_[p_scope].insert(p_task);
	}
}

void TaskScheduler::escape(Object *p_task) {
	auto parent = parents_.extract(p_task);
	if (!parent) return;
	auto children = children_.find(parent.mapped());
	children->second.erase(p_task);
	if (children->second.empty()) children_.erase(children);
	vm_.release_object(p_task);
}

void TaskScheduler::end_scope(Object *p_scope) {
	auto children = children_.extract(p_scope);
	if (!children) return;
	for (Object *task : children.mapped()) {
		parents_.erase(task);
		cancel(task);
		vm_.release_object(task);
	}
}

void Interpreter::scope_op(const ir::Function &p_fn, const ir::Instruction &p_in) {
	Slot *r = stack_.data() + frames_.back().base;
	if (p_in.op == ir::Op::TaskEscape) {
		if (!tasks_) return;
		const Slot value = r[p_in.a];
		auto *task = p_fn.registers[p_in.a] == ir::Kind::Obj ? static_cast<Object *>(value.p) :
				any::tag(value) == AnyTag::Object ? static_cast<Object *>(any::pointer(value)) : nullptr;
		tasks_->escape(task);
		return;
	}
	auto *owner = static_cast<Object *>(r[p_in.a].p);
	auto *task = static_cast<Object *>(r[p_in.b].p);
	if (owner && task) {
		const auto &name = module_.classes[owner->klass].name;
		const auto &fields = module_.classes[task->klass].fields;
		if ((name.find("$task:") == 0 || name.find("$stream:") == 0) && fields.size() > ir::async_protocol::ERROR &&
				fields.front().name == "$status") {
			task_scheduler().child(owner, task);
			return;
		}
	}
	raise(module_.type_error_class, "Invalid scoped task.");
}

} // namespace kas3::vm
