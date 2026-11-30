#include "lower_sequences.h"
#include "lower_statements.h"
#include "lower_sequence_frames.h"

namespace kas3 {
namespace ir {

namespace {

uint32_t method(Module &p_module, uint32_t p_owner, const std::string &p_name, Kind p_result, uint32_t p_file, uint32_t p_position) {
	Function f;
	f.name = p_module.classes[p_owner].name + "/" + p_name;
	f.owner = p_owner;
	f.file = p_file;
	f.position = p_position;
	f.required = f.parameters = 1;
	f.registers = { Kind::Obj };
	f.result = p_result;
	p_module.functions.push_back(std::move(f));
	return static_cast<uint32_t>(p_module.functions.size() - 1);
}

} // namespace

// Qualify nominal types even inside a callback so identically named classes from two packages never share a sequence.
std::string Sequences::element_name(const Type *p_type) {
	if (p_type->kind == Type::Instance) {
		return l_.class_name(p_type->symbol);
	}
	if (p_type->kind == Type::Callback) {
		std::string parameters = "(";
		for (const Type *parameter : p_type->parameters) {
			parameters += (parameters.size() == 1 ? "" : ", ") + element_name(parameter);
		}
		return parameters + ")=>" + element_name(p_type->element);
	}
	if (p_type->kind == Type::Stream) {
		return "Stream.<" + element_name(p_type->element) + ">";
	}
	if (p_type->kind == Type::Task) {
		return p_type->element->kind == Type::Void ? "Task" : "Task.<" + element_name(p_type->element) + ">";
	}
	if (p_type->kind == Type::FixedArray) {
		return "[]" + element_name(p_type->element);
	}
	if (p_type->kind == Type::Vector || p_type->kind == Type::Sequence || p_type->kind == Type::ClassObject) {
		const char *name = p_type->kind == Type::Vector ? "Vector.<" : p_type->kind == Type::Sequence ? "Sequence.<" : "Class.<";
		return name + element_name(p_type->element) + ">";
	}
	return l_.compilation_.type_name(p_type);
}

uint32_t Sequences::base(const Type *p_sequence) {
	if (const auto found = l_.sequence_classes_.find(p_sequence); found != l_.sequence_classes_.end()) {
		return found->second;
	}
	const Type *element = p_sequence->element;
	Kind kind = Kind::Any;
	l_.kind_of(element, &kind);
	const auto check = l_.check_for(element, kind);
	Class klass;
	klass.name = "Sequence.<" + element_name(element) + ">";
	klass.fields.push_back({ "$current", kind, kind == Kind::Obj ? check.value_or(NONE) : NONE });
	if (is_engine(kind) && element->symbol) {
		klass.fields.front().engine_type = godot_name(element->symbol->name, {}).value_or("");
	}
	const uint32_t index = static_cast<uint32_t>(l_.module_.classes.size());
	l_.module_.classes.push_back(std::move(klass));
	l_.sequence_classes_[p_sequence] = index;
	const uint32_t file = l_.file(l_.unit_);
	const uint32_t advance = method(l_.module_, index, "$advance", Kind::Bool, file, 0);
	Function &empty = l_.module_.functions[advance];
	empty.registers.push_back(Kind::Bool);
	empty.code = { { Op::ConstBool, 1, 0 }, { Op::Return, 1 } };
	const uint32_t close = method(l_.module_, index, "$close", Kind::Void, file, 0);
	l_.module_.functions[close].code = { { Op::ReturnVoid } };
	l_.module_.classes[index].methods = { advance, close };
	return index;
}

void Sequences::yield_value(Yield *p_yield) {
	const Type *element = l_.result_type_->element;
	Kind kind = Kind::Any;
	l_.kind_of(element, &kind);
	const uint32_t value = l_.typed(p_yield->value, element, kind);
	const uint32_t pc = l_.emit(Op::Return, p_yield->offset, value);
	// Close resumes immediately after this marker. An ordinary advance skips the cleanup branch.
	Statements(l_).leave_return(p_yield->offset, NONE);
	l_.yields_.emplace_back(pc, l_.here());
}

void Sequences::finish(FunctionDecl *p_decl) {
	const uint32_t klass = base(l_.result_type_);
	const std::string_view source = l_.unit_->source.text();
	make_sequence_frame(l_.module_, l_.function_index_, klass, l_.yields_, source.substr(p_decl->offset, p_decl->end - p_decl->offset), l_.debugging_);
}

} // namespace ir
} // namespace kas3
