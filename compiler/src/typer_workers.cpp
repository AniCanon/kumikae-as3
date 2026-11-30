#include "../godot/worker_api.h"
#include "typer.h"

namespace kas3 {

bool Typer::worker_payload(const Type *p_type, WorkerPayload p_use) {
	std::vector<const Type *> pending{ p_type };
	std::unordered_set<const Type *> seen;
	while (!pending.empty()) {
		const Type *type = pending.back();
		pending.pop_back();
		if (!seen.insert(type).second || type->kind == Type::Unknown) {
			continue;
		}
		if (type->kind == Type::Vector) {
			pending.push_back(type->element);
			continue;
		}
		Symbol *symbol = type->symbol;
		if (type->kind != Type::Instance || !symbol || symbol->kind != SymbolKind::Class) {
			return false;
		}
		if (symbol->unit->is_declaration) {
			if (symbol->package == godot_ && (worker_api::value(symbol->name) || (p_use != WorkerPayload::JobInput && symbol->name == "Image") ||
					(p_use == WorkerPayload::JobResult && symbol->name == "AStar2D"))) {
				continue;
			}
			bool scalar = false;
			for (auto name : { "Boolean", "byte", "int", "uint", "Int64", "float", "Number", "String", "Array", "Object" }) {
				scalar |= symbol == compilation_.builtin(name);
			}
			if (!scalar && !(symbol->unit->is_builtin && symbol->name == "AtomicInt")) {
				return false;
			}
			continue;
		}
		if (symbol->modifiers & Modifiers::Dynamic) {
			return false;
		}
		if (symbol->klass->base && symbol->klass->base != compilation_.object_class()) {
			pending.push_back(compilation_.instance_type(symbol->klass->base));
		}
		for (const auto &[name, member] : symbol->klass->members) {
			if (member->kind == SymbolKind::Field) {
				pending.push_back(compilation_.type_of(member->type));
			}
		}
	}
	return true;
}

namespace {

bool handles(Compilation &p_compilation, Symbol *p_handler, const Type *p_worker) {
	if (!p_handler || p_handler->kind != SymbolKind::Class || p_handler->unit->is_declaration) {
		return false;
	}
	std::vector<Symbol *> interfaces;
	for (auto *base = p_handler; base && base->klass; base = base->klass->base) {
		if (base->unit->is_declaration && base != p_compilation.object_class()) {
			return false;
		}
		interfaces.insert(interfaces.end(), base->klass->interfaces.begin(), base->klass->interfaces.end());
	}
	std::unordered_set<Symbol *> seen;
	while (!interfaces.empty()) {
		Symbol *iface = interfaces.back();
		interfaces.pop_back();
		if (!iface || !seen.insert(iface).second) {
			continue;
		}
		auto *member = find_in(iface->klass->members, "onMessage");
		if (member && member->kind == SymbolKind::Method) {
			auto *decl = static_cast<FunctionDecl *>(member->node);
			if (decl->parameters.count == 1 && !decl->parameters[0].is_rest && !decl->parameters[0].default_value &&
					p_compilation.type_of(decl->parameters[0].type) == p_worker->element &&
					p_compilation.type_of(decl->return_type) == p_worker->second_element) {
				return true;
			}
		}
		interfaces.insert(interfaces.end(), iface->klass->interfaces.begin(), iface->klass->interfaces.end());
	}
	return false;
}
} // namespace

void Typer::check_worker(New *p_new, const Type *p_worker) {
	for (const Type *type : { p_worker->element, p_worker->second_element }) {
		if (!worker_payload(type)) {
			error(p_new->offset, quoted(compilation_.type_name(type)) + " cannot be copied between worker interpreters");
			return;
		}
	}
	if (p_new->arguments.count != 3) {
		error(p_new->offset, "Worker requires a handler class, a reply callback and a failure callback");
		return;
	}
	Expr *handler = p_new->arguments[0];
	Symbol *klass = handler->kind == NodeKind::Name ? static_cast<Name *>(handler)->symbol :
			handler->kind == NodeKind::Member ? static_cast<Member *>(handler)->resolved() : nullptr;
	if (!handles(compilation_, klass, p_worker)) {
		error(handler->offset, "a worker handler must implement an interface declaring public onMessage(" +
				compilation_.type_name(p_worker->element) + "):" + compilation_.type_name(p_worker->second_element));
	} else {
		compilation_.worker_root(unit_, klass);
		if (klass->klass->constructor) {
			const auto *ctor = static_cast<FunctionDecl *>(klass->klass->constructor->node);
			if (ctor->parameters.count && !ctor->parameters[0].default_value && !ctor->parameters[0].is_rest) {
				error(handler->offset, "a worker handler must be constructible without arguments");
			}
		}
	}
	for (uint32_t i = 1; i < 3; ++i) {
		Expr *callback = p_new->arguments[i];
		const Type *expected = compilation_.callback_type({ uint_, i == 1 ? p_worker->second_element : string_ }, compilation_.void_type());
		if (callback->type->kind == Type::Null || !callback_fits(callback, expected)) {
			error(callback->offset, "worker callback requires " + compilation_.type_name(expected));
		}
	}
}

} // namespace kas3
