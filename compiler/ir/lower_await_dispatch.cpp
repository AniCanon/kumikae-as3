#include "lower_await_dispatch.h"
#include "lower_tasks.h"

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

FunctionDecl *AwaitDispatch::method(const FunctionDecl *p_decl, uint32_t p_class) {
	const auto slot = l_.slots_.find(p_decl);
	if (slot == l_.slots_.end()) return nullptr;
	const auto &klass = l_.module_.classes[p_class];
	const auto &table = p_decl->symbol->owner->kind == SymbolKind::Interface ? klass.interface_methods : klass.methods;
	if (slot->second >= table.size() || table[slot->second] == NONE) return nullptr;
	if (methods_.empty()) {
		methods_.resize(l_.module_.functions.size());
		for (const auto &[decl, index] : l_.functions_) methods_[index] = decl->symbol;
	}
	const Symbol *symbol = methods_[table[slot->second]];
	return symbol && symbol->kind == SymbolKind::Method && symbol->node ? static_cast<FunctionDecl *>(symbol->node) : nullptr;
}

uint32_t AwaitDispatch::body(std::unordered_map<const FunctionDecl *, uint32_t> &r_bodies, FunctionDecl *p_decl) {
	auto [entry, fresh] = r_bodies.emplace(p_decl, static_cast<uint32_t>(l_.module_.functions.size()));
	if (fresh) l_.module_.functions.emplace_back();
	return entry->second;
}

AwaitDispatch::Body AwaitDispatch::kind(FunctionDecl *p_decl) {
	auto [entry, fresh] = kinds_.emplace(p_decl, Body::Factory);
	if (fresh) {
		Tasks tasks(l_);
		if (tasks.scalar_leaf(p_decl)) entry->second = Body::Scalar;
		else if (tasks.can_start(p_decl)) entry->second = Body::Start;
	}
	return entry->second;
}

AwaitEntry AwaitDispatch::direct(FunctionDecl *p_decl) {
	if (!p_decl || !l_.functions_.count(p_decl)) return {};
	switch (kind(p_decl)) {
		case Body::Scalar: return { body(l_.ready_bodies_, p_decl), Op::Call, true };
		case Body::Start: return { body(l_.start_bodies_, p_decl) };
		case Body::Factory: return {};
	}
	return {};
}

AwaitEntry AwaitDispatch::family(FunctionDecl *p_decl, uint32_t p_receiver) {
	// Include classes the host can instantiate even when no AS3 expression constructs them.
	std::vector<std::pair<uint32_t, FunctionDecl *>> classes;
	for (uint32_t i = 0; i < l_.module_.classes.size(); ++i) {
		if (l_.module_.classes[i].is_interface || !belongs(l_.module_, i, p_receiver)) continue;
		auto *decl = method(p_decl, i);
		if (!decl || !decl->is_async) return {};
		classes.emplace_back(i, decl);
	}
	if (classes.empty()) return {};
	if (std::all_of(classes.begin(), classes.end(), [&](const auto &item) { return item.second == classes.front().second; })) {
		return direct(classes.front().second);
	}
	bool scalar = true;
	bool eligible = false;
	for (const auto &[index, decl] : classes) {
		const Body type = kind(decl);
		scalar = scalar && type == Body::Scalar;
		eligible = eligible || type != Body::Factory;
	}
	if (!eligible) return {};
	const uint32_t slot = static_cast<uint32_t>(l_.module_.interface_methods.size());
	l_.module_.interface_methods.push_back("$await:" + l_.module_.classes[p_receiver].name + "/" + std::string(p_decl->name));
	for (const auto &[index, decl] : classes) {
		// A heterogeneous slot has one ABI. Box a leaf result or the ordinary factory's Task.
		uint32_t target;
		if (scalar) target = body(l_.ready_bodies_, decl);
		else if (kind(decl) == Body::Start) target = body(l_.start_bodies_, decl);
		else target = body(l_.boxed_await_bodies_, decl);
		auto &table = l_.module_.classes[index].interface_methods;
		table.resize(slot + 1, NONE);
		table[slot] = target;
	}
	return { slot, Op::CallInterface, scalar };
}

AwaitEntry AwaitDispatch::target(Call *p_call, Symbol *p_symbol) {
	if (!p_symbol || !p_symbol->node || p_symbol->node->kind != NodeKind::FunctionDecl) return {};
	auto *decl = static_cast<FunctionDecl *>(p_symbol->node);
	Expr *receiver = p_call->callee->kind == NodeKind::Member ? static_cast<Member *>(p_call->callee)->object : nullptr;
	if (p_symbol->kind != SymbolKind::Method || p_symbol->is_static() || (p_symbol->modifiers & (Modifiers::Private | Modifiers::Final)) ||
			(p_symbol->owner->modifiers & Modifiers::Final) || (receiver && receiver->kind == NodeKind::SuperExpr)) return direct(decl);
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
	if (nominal == l_.classes_.end()) return {};
	if (exact) {
		const uint32_t concrete = l_.classes_.at(exact);
		return belongs(l_.module_, concrete, nominal->second) ? direct(method(decl, concrete)) : AwaitEntry{};
	}
	auto &cache = families_[decl];
	const auto found = cache.find(nominal->second);
	if (found != cache.end()) return found->second;
	return cache.emplace(nominal->second, family(decl, nominal->second)).first->second;
}

} // namespace kas3::ir
