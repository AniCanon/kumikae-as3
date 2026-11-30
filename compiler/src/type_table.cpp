// The types pass: the static type of every expression, and what `a.b` refers to.
//
// This pass reports only what member access can get wrong: a member that does not exist, or that the code
// may not reach. Whether a value fits where it is used is the next pass's work. A type that cannot be worked
// out is `unknown`, which never causes a further error.
//
// Recursion follows the syntax tree, which the parser keeps under about 512 levels.
#include "names.h"

#include <map>
#include <unordered_set>
#include <algorithm>
#include <cstdlib>

namespace kas3 {


const Type *Compilation::instance_type(Symbol *p_class) {
	if (!p_class) {
		return &unknown_;
	}
	if (p_class == task_) {
		return task_type(&void_);
	}
	if (p_class == vector_) {
		return vector_type(&any_);
	}
	auto found = instance_types_.find(p_class);
	if (found != instance_types_.end()) {
		return found->second;
	}
	types_.emplace_back();
	Type *type = &types_.back();
	type->kind = Type::Instance;
	type->symbol = p_class;
	instance_types_.emplace(p_class, type);
	return type;
}

const Type *Compilation::task_type(const Type *p_value) {
	return element_type(p_value, Type::Task, task_types_);
}

const Type *Compilation::stream_type(const Type *p_value) {
	return element_type(p_value, Type::Stream, stream_types_);
}

const Type *Compilation::function_result(const FunctionDecl *p_function, const Type *p_element) {
	const Type *declared = type_of(p_function->return_type, p_element);
	return p_function->is_async && declared->kind != Type::Stream ? task_type(declared) : declared;
}

const Type *Compilation::worker_type(const Type *p_input, const Type *p_output) {
	auto &outputs = worker_types_[p_input];
	const auto found = outputs.find(p_output);
	if (found != outputs.end()) {
		return found->second;
	}
	types_.emplace_back();
	Type &type = types_.back();
	type.kind = Type::Worker;
	type.symbol = worker_;
	type.element = p_input;
	type.second_element = p_output;
	outputs.emplace(p_output, &type);
	return &type;
}

const Type *Compilation::vector_type(const Type *p_element, bool p_fixed_array) {
	return p_fixed_array ? element_type(p_element, Type::FixedArray, fixed_array_types_)
						 : element_type(p_element, Type::Vector, vector_types_);
}

const Type *Compilation::element_type(const Type *p_element, Type::Kind p_kind, ElementTypes &r_types) {
	auto found = r_types.find(p_element);
	if (found != r_types.end()) {
		return found->second;
	}
	types_.emplace_back();
	Type *type = &types_.back();
	type->kind = p_kind;
	if (p_kind == Type::Task) {
		type->symbol = task_;
	} else if (p_kind == Type::Stream) {
		type->symbol = stream_;
	}
	type->element = p_element;
	r_types.emplace(p_element, type);
	return type;
}

const Type *Compilation::class_object_type(const Type *p_instance) {
	auto found = class_object_types_.find(p_instance);
	if (found != class_object_types_.end()) {
		return found->second;
	}
	types_.emplace_back();
	Type *type = &types_.back();
	type->kind = Type::ClassObject;
	type->element = p_instance;
	class_object_types_.emplace(p_instance, type);
	return type;
}

const Type *Compilation::callback_type(std::vector<const Type *> p_parameters, const Type *p_result) {
	for (const Type *known : callback_types_) {
		if (known->element == p_result && known->parameters == p_parameters) {
			return known;
		}
	}
	types_.emplace_back();
	Type *type = &types_.back();
	type->kind = Type::Callback;
	type->symbol = builtin("Function");
	type->element = p_result;
	type->parameters = std::move(p_parameters);
	callback_types_.push_back(type);
	return type;
}

// Type arguments nest at most Parser::MAX_TYPE_DEPTH deep.
const Type *Compilation::type_of(const TypeRef *p_type, const Type *p_element) {
	if (!p_type || p_type->form == TypeRef::Any) {
		return &any_;
	}
	if (p_type->form == TypeRef::Void) {
		return &void_;
	}
	if (p_type->form == TypeRef::FixedArray) {
		return vector_type(type_of(p_type->argument, p_element), true);
	}
	if (p_type->form == TypeRef::Callback) {
		std::vector<const Type *> parameters;
		for (TypeRef *part : p_type->parameters) {
			parameters.push_back(type_of(part));
		}
		return callback_type(std::move(parameters), type_of(p_type->argument));
	}
	if (!p_type->symbol) {
		return &unknown_;
	}
	if (p_type->form == TypeRef::Applied) {
		const Type *element = type_of(p_type->argument, p_element);
		if (p_type->symbol == task_) {
			return task_type(element);
		}
		if (p_type->symbol == stream_) {
			return stream_type(element);
		}
		if (p_type->symbol == worker_) {
			return worker_type(element, type_of(p_type->second_argument));
		}
		return p_type->symbol == sequence_ ? element_type(element, Type::Sequence, sequence_types_) : vector_type(element);
	}
	if (p_type->symbol == element_) {
		return p_element ? p_element : &unknown_;
	}
	return instance_type(p_type->symbol);
}

Symbol *Compilation::builtin(std::string_view p_name) const {
	if (p_name == "Cancelled") return cancelled_;
	if (p_name == "Task") {
		return task_;
	}
	if (p_name == "Stream") {
		return stream_;
	}
	if (p_name == "byte") {
		return byte_;
	}
	if (p_name == "float") {
		return float_;
	}
	auto found = top_level_->definitions.find(p_name);
	return found != top_level_->definitions.end() && found->second->unit->is_builtin ? found->second : nullptr;
}

std::string Compilation::type_name(const Type *p_type) const {
	// Written as a loop over the wrappers, then unwound.
	std::string prefix;
	std::string suffix;
	for (;;) {
		if (!p_type) {
			return prefix + "(none)" + suffix;
		}
		switch (p_type->kind) {
			case Type::Any:
				return prefix + "*" + suffix;
			case Type::Void:
				return prefix + "void" + suffix;
			case Type::Null:
				return prefix + "null" + suffix;
			case Type::Unknown:
				return prefix + "?" + suffix;
			case Type::Instance:
				return prefix + std::string(p_type->symbol->name) + suffix;
			case Type::FixedArray:
				prefix += "[]";
				break;
			case Type::Task:
				if (p_type->element->kind == Type::Void) {
					return prefix + "Task" + suffix;
				}
				prefix += "Task.<";
				suffix = ">" + suffix;
				break;
			case Type::Stream:
				prefix += "Stream.<";
				suffix = ">" + suffix;
				break;
			case Type::Worker:
				return prefix + "Worker.<" + type_name(p_type->element) + ", " + type_name(p_type->second_element) + ">" + suffix;
			case Type::Sequence:
			case Type::Vector:
				prefix += p_type->kind == Type::Sequence ? "Sequence.<" : "Vector.<";
				suffix = ">" + suffix;
				break;
			case Type::Callback:
				prefix += "(";
				for (size_t i = 0; i < p_type->parameters.size(); ++i) {
					prefix += (i ? ", " : "") + type_name(p_type->parameters[i]);
				}
				prefix += ")=>";
				break;
			case Type::ClassObject:
				prefix += "Class.<";
				suffix = ">" + suffix;
				break;
		}
		p_type = p_type->element;
	}
}

std::string Compilation::dump_types() const {
	std::string result;
	int shown = 0;
	for (const Unit *file : files_) {
		const Unit &unit = *file;
		shown += unit.is_declaration ? 0 : 1;
	}
	for (const Unit *file : files_) {
		const Unit &unit = *file;
		if (unit.is_declaration) {
			continue;
		}
		if (shown > 1) {
			result += "# " + unit.source.path() + "\n";
		}
		std::vector<TypedExpression> typed = unit.typed;
		std::stable_sort(typed.begin(), typed.end(),
				[](const TypedExpression &p_a, const TypedExpression &p_b) { return p_a.offset < p_b.offset; });
		for (const TypedExpression &item : typed) {
			Position at = unit.source.position(item.offset);
			result += std::to_string(at.line) + ":" + std::to_string(at.column) + " " + type_name(item.type) + "\n";
		}
	}
	return result;
}

} // namespace kas3
