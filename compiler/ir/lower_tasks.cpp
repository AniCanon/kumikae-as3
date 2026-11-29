#include "lower_tasks.h"
#include "async_protocol.h"
#include "lower_sequences.h"
#include "lower_task_frames.h"

namespace kas3 {
namespace ir {

uint32_t Tasks::base(const Type *p_task) {
	if (const auto known = l_.task_classes_.find(p_task); known != l_.task_classes_.end()) {
		return known->second;
	}
	const Type *value = p_task->element;
	const bool empty = value->kind == Type::Void;
	Kind kind = Kind::Any;
	if (!empty) {
		l_.kind_of(value, &kind);
	}
	Class task;
	task.name = empty ? "Task" : "Task.<" + Sequences(l_).element_name(value) + ">";
	Field result{ "$result", kind };
	if (kind == Kind::Obj) {
		result.klass = l_.check_for(value, kind).value_or(NONE);
	}
	if (is_engine(kind) && value->symbol) {
		result.engine_type = godot_name(value->symbol->name, {}).value_or("");
	}
	task.fields = { { "$status", Kind::I32 }, std::move(result), { "$error", Kind::Any } };
	const uint32_t index = static_cast<uint32_t>(l_.module_.classes.size());
	l_.task_classes_[p_task] = index;
	Function resume;
	resume.name = task.name + "/$resume";
	resume.file = l_.file(l_.unit_);
	resume.owner = index;
	resume.required = resume.parameters = 1;
	resume.registers = { Kind::Obj };
	resume.code = { { Op::ReturnVoid } };
	task.methods = { static_cast<uint32_t>(l_.module_.functions.size()) };
	l_.module_.functions.push_back(std::move(resume));
	l_.module_.classes.push_back(std::move(task));
	return index;
}

} // namespace ir
} // namespace kas3
