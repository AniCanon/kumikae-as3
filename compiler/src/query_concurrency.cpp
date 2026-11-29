// Instantiate the built-in signatures whose types come from the worker or the submitted function.
#include "query.h"

namespace kas3 {

const Symbol *Queries::callee_symbol(const Expr *p_callee) {
	if (!p_callee) return nullptr;
	if (p_callee->kind == NodeKind::TypeApply) p_callee = static_cast<const TypeApply *>(p_callee)->base;
	if (p_callee->kind == NodeKind::Name) return static_cast<const Name *>(p_callee)->symbol;
	if (p_callee->kind == NodeKind::Member) return static_cast<const Member *>(p_callee)->resolved();
	return nullptr;
}

const Type *Queries::receiver_type(const Expr *p_callee) {
	if (!p_callee) return nullptr;
	if (p_callee->kind == NodeKind::Member) {
		const auto *object = static_cast<const Member *>(p_callee)->object;
		return object ? object->type : nullptr;
	}
	const auto *type = p_callee->type;
	return type && type->kind == Type::ClassObject ? type->element : nullptr;
}

std::optional<SignatureHelp> Queries::concurrent_signature(const Symbol *p_symbol, const Type *p_receiver, const Call *p_call) const {
	const auto *decl = function_declaration(p_symbol);
	if (!decl) return std::nullopt;
	const Symbol *method = decl->symbol;
	if (!method) return std::nullopt;
	SignatureHelp help;
	std::string result;
	if (p_receiver && p_receiver->kind == Type::Worker && method->owner == compilation_.worker_class()) {
		const auto input = compilation_.type_name(p_receiver->element);
		if (method == method->owner->klass->constructor) {
			help.label = "function " + compilation_.type_name(p_receiver);
			help.parameters = { "handler:Class", "onReply:(uint, " + compilation_.type_name(p_receiver->second_element) + ")=>void",
				"onFailure:(uint, String)=>void" };
		} else if (method->name == "post") {
			help.label = "function post";
			help.parameters = { "message:" + input };
			result = ":uint";
		} else {
			return std::nullopt;
		}
	} else if (p_call && p_call->arguments.count && p_call->type && p_call->type->kind != Type::Unknown &&
			method->owner == compilation_.builtin("Task") && method->is_static()) {
		if (method->name == "run") {
			const auto *work = function_declaration(callee_symbol(p_call->arguments[0]));
			if (!work || !work->symbol) return std::nullopt;
			help.parameters.push_back(parameter_text(*method->unit, decl->parameters[0]));
			for (const auto &parameter : work->parameters) {
				help.parameters.push_back(parameter_text(*work->symbol->unit, parameter));
			}
		} else if (method->name == "all" || method->name == "any" || method->name == "results") {
			const auto *vector = p_call->arguments[0]->type;
			if (!vector || vector->kind != Type::Vector) return std::nullopt;
			help.parameters = { "tasks:" + compilation_.type_name(vector) };
		} else {
			return std::nullopt;
		}
		help.label = "static function " + method->name;
		result = ":" + compilation_.type_name(p_call->type);
	} else {
		return std::nullopt;
	}
	help.documentation = documentation(method);
	help.label += '(';
	for (size_t i = 0; i < help.parameters.size(); ++i) {
		if (i) help.label += ", ";
		help.label += help.parameters[i];
	}
	help.label += ")" + result;
	return help;
}

std::string Queries::describe_at(const Unit &p_unit, const Occurrence &p_occurrence) const {
	const Symbol *symbol = p_occurrence.symbol;
	if (!p_occurrence.is_declaration && (symbol == compilation_.worker_class() ||
			symbol->owner == compilation_.worker_class() || symbol->owner == compilation_.builtin("Task"))) {
		for (const auto *node : context_nodes(p_unit)) {
			const auto *call = node->kind == NodeKind::Call ? static_cast<const Call *>(node) : nullptr;
			const auto *callee = call ? call->callee : node->kind == NodeKind::New ? static_cast<const New *>(node)->callee : nullptr;
			if (!callee || callee->offset > p_occurrence.offset || callee->end <= p_occurrence.offset ||
					callee_symbol(callee) != symbol) continue;
			const Expr *name = callee->kind == NodeKind::TypeApply ? static_cast<const TypeApply *>(callee)->base : callee;
			const auto offset = name->kind == NodeKind::Member ? static_cast<const Member *>(name)->name_offset : name->offset;
			if (offset != p_occurrence.offset) continue;
			if (auto typed = concurrent_signature(symbol, receiver_type(callee), call)) return typed->label;
		}
	}
	return describe(symbol);
}

} // namespace kas3
