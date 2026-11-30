#include "typer.h"

namespace kas3 {

bool Typer::is_signal(const Type *p_type) const {
	return p_type && p_type->kind == Type::Instance && godot_ && p_type->symbol->unit->is_declaration &&
			p_type->symbol->package == godot_ && p_type->symbol->name == "Signal";
}

const Type *Typer::signal_result(Expr *p_signal) {
	const Symbol *signal = p_signal->kind == NodeKind::Name ? static_cast<Name *>(p_signal)->symbol :
			p_signal->kind == NodeKind::Member ? static_cast<Member *>(p_signal)->resolved() : nullptr;
	if (signal && signal->getter && signal->owner && signal->unit->is_declaration && signal->owner->package == godot_) {
		for (const auto &tag : signal->getter->metadata) {
			if (tag.name == "SignalResult") {
				const auto name = tag_arguments(tag).returns;
				if (name == "void") return compilation_.void_type();
				if (const Type *result = tag_type(signal->owner, tag, name)) return result;
			}
		}
	}
	return any_;
}

const Type *Typer::task_call(Symbol *p_symbol, Call *p_call) {
	const auto &given = p_call->arguments;
	const auto name = p_symbol->name;
	if (name == "supportsWorkerType") return boolean_;
	if (name == "delay") {
		return compilation_.task_type(compilation_.void_type());
	}
	if (!given.count) {
		return unknown_; // The normal argument check reported the missing argument.
	}
	if (name == "run") {
		Expr *work = given[0];
		Symbol *target = work->kind == NodeKind::Name ? static_cast<Name *>(work)->symbol :
				work->kind == NodeKind::Member ? static_cast<Member *>(work)->resolved() : nullptr;
		if (!target || !(target->kind == SymbolKind::Function || (target->kind == SymbolKind::Method && target->is_static())) ||
				target->unit->is_declaration || static_cast<FunctionDecl *>(target->node)->is_async) {
			error(work->offset, "Task.run requires a named synchronous static method or package function");
			return unknown_;
		}
		auto *job = static_cast<FunctionDecl *>(target->node);
		arguments(job, target->name, { given.items + 1, given.count - 1 }, p_call->offset, nullptr);
		const Type *result = compilation_.type_of(job->return_type);
		for (const auto &parameter : job->parameters) {
			if (parameter.is_rest || !worker_payload(compilation_.type_of(parameter.type), WorkerPayload::JobInput)) {
				error(work->offset, "Task.run requires copyable worker parameters");
				return unknown_;
			}
		}
		if (result->kind != Type::Void && !worker_payload(result, WorkerPayload::JobResult)) {
			error(work->offset, "Task.run requires a copyable worker result");
			return unknown_;
		}
		compilation_.worker_root(unit_, target);
		return compilation_.task_type(result);
	}
	const Type *list = given[0]->type;
	if (list->kind == Type::Unknown) {
		return unknown_;
	}
	const bool needs_value = name == "results";
	if (list->kind != Type::Vector || list->element->kind != Type::Task ||
			(needs_value && list->element->element->kind == Type::Void)) {
		error(given[0]->offset, "Task." + std::string(name) + " requires a Vector of tasks" +
				(needs_value ? " with a result type" : ""));
		return unknown_;
	}
	const Type *value = list->element->element;
	if (name == "results") {
		return compilation_.stream_type(value);
	}
	if (name == "any") {
		return compilation_.task_type(int_);
	}
	return compilation_.task_type(value->kind == Type::Void ? value : compilation_.vector_type(value));
}

const Type *Typer::awaited(Expr *p_value, uint32_t p_offset) {
	const Type *type = expression(p_value);
	if (type->kind == Type::Task) {
		return type->element;
	}
	if (is_signal(type)) {
		return signal_result(p_value);
	}
	if (type->kind != Type::Unknown) {
		error(p_offset, "await requires a Task or a Godot signal");
	}
	return unknown_;
}

} // namespace kas3
