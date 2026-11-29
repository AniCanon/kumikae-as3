#include "lower_await_dispatch.h"

namespace kas3::ir {

const Symbol *AwaitDispatch::constructed(Expr *p_expr) const {
	if (!p_expr || p_expr->kind != NodeKind::New) return nullptr;
	const Symbol *name = l_.callee_symbol(static_cast<New *>(p_expr)->callee);
	return name && name->kind == SymbolKind::Class && l_.classes_.count(name) ? name : nullptr;
}

// A local may be read before initialization. A null receiver still evaluates its arguments and throws
// at the call. Every non-null value must come from the same concrete construction, even in a closure.
void AwaitDispatch::index_locals(Unit &p_unit) {
	if (!scanned_.insert(&p_unit).second) return;
	walk(p_unit.tree, [&](Node *node) {
		Expr *write = nullptr;
		switch (node->kind) {
			case NodeKind::VarDecl:
				for (const auto &d : static_cast<VarDecl *>(node)->declarators) {
					if (!d.symbol || d.symbol->kind != SymbolKind::Local) continue;
					if (!locals_.emplace(d.symbol, constructed(d.initializer)).second) locals_[d.symbol] = nullptr;
				}
				break;
			case NodeKind::Assign: write = static_cast<Assign *>(node)->target; break;
			case NodeKind::Postfix: write = static_cast<Postfix *>(node)->operand; break;
			case NodeKind::Unary: {
				auto *unary = static_cast<Unary *>(node);
				if (unary->op == TokenKind::PlusPlus || unary->op == TokenKind::MinusMinus) write = unary->operand;
				break;
			}
			case NodeKind::ForIn: {
				auto *loop = static_cast<ForIn *>(node);
				write = loop->target;
				if (loop->declaration) for (const auto &d : loop->declaration->declarators) locals_[d.symbol] = nullptr;
				break;
			}
			default: break;
		}
		if (write && write->kind == NodeKind::Name) locals_[static_cast<Name *>(write)->symbol] = nullptr;
	});
}

static bool belongs(const Module &p_module, uint32_t p_class, uint32_t p_type) {
	if (p_module.classes[p_type].is_interface) {
		const auto &interfaces = p_module.classes[p_class].interfaces;
		return std::find(interfaces.begin(), interfaces.end(), p_type) != interfaces.end();
	}
	for (uint32_t at = p_class; at != NONE; at = p_module.classes[at].base) {
		if (at == p_type) return true;
	}
	return false;
}

FunctionDecl *AwaitDispatch::implementation(const FunctionDecl *p_decl, uint32_t p_receiver, bool p_exact) {
	const auto slot = l_.slots_.find(p_decl);
	if (slot == l_.slots_.end()) return nullptr;
	const bool interface = p_decl->symbol->owner->kind == SymbolKind::Interface;
	auto entry = [&](const Class &klass) {
		const auto &table = interface ? klass.interface_methods : klass.methods;
		return slot->second < table.size() ? table[slot->second] : NONE;
	};
	const Module &module = l_.module_;
	uint32_t chosen = NONE;
	if (p_exact) {
		chosen = entry(module.classes[p_receiver]);
	} else {
		// A scene, a Class value or a host can instantiate any script class, even without an AS3 new.
		for (uint32_t i = 0; i < module.classes.size(); ++i) {
			const Class &klass = module.classes[i];
			if (klass.is_interface || !belongs(module, i, p_receiver)) continue;
			const uint32_t fn = entry(klass);
			if (fn == NONE || (chosen != NONE && chosen != fn)) return nullptr;
			chosen = fn;
		}
	}
	if (chosen == NONE) return nullptr;
	if (methods_.empty()) {
		methods_.resize(module.functions.size());
		for (const auto &[decl, index] : l_.functions_) methods_[index] = decl->symbol;
	}
	Symbol *method = methods_[chosen];
	return method && method->kind == SymbolKind::Method && method->node ? static_cast<FunctionDecl *>(method->node) : nullptr;
}

FunctionDecl *AwaitDispatch::target(Call *p_call, Symbol *p_symbol) {
	if (!p_symbol || !p_symbol->node || p_symbol->node->kind != NodeKind::FunctionDecl) return nullptr;
	auto *decl = static_cast<FunctionDecl *>(p_symbol->node);
	Expr *receiver = p_call->callee->kind == NodeKind::Member ? static_cast<Member *>(p_call->callee)->object : nullptr;
	if (p_symbol->kind != SymbolKind::Method || p_symbol->is_static() || (p_symbol->modifiers & (Modifiers::Private | Modifiers::Final)) ||
			(p_symbol->owner->modifiers & Modifiers::Final) || (receiver && receiver->kind == NodeKind::SuperExpr)) return decl;
	const Symbol *exact = constructed(receiver);
	if (!exact && receiver && receiver->kind == NodeKind::Name) {
		const auto *symbol = static_cast<Name *>(receiver)->symbol;
		if (symbol && symbol->kind == SymbolKind::Local && symbol->unit) {
			index_locals(*symbol->unit);
			const auto it = locals_.find(symbol);
			if (it != locals_.end()) exact = it->second;
		}
	}
	const Symbol *type = receiver && receiver->type ? receiver->type->symbol : p_symbol->owner;
	const auto nominal = l_.classes_.find(type);
	if (nominal == l_.classes_.end()) return nullptr;
	if (exact) {
		const uint32_t concrete = l_.classes_.at(exact);
		return belongs(l_.module_, concrete, nominal->second) ? implementation(decl, concrete, true) : nullptr;
	}
	auto &family = families_[decl];
	const auto found = family.find(nominal->second);
	if (found != family.end()) return found->second;
	return family.emplace(nominal->second, implementation(decl, nominal->second, false)).first->second;
}

} // namespace kas3::ir
