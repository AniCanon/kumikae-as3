#include "worker_effects.h"

#include <set>

namespace kas3 {

void WorkerEffects::root(Unit &p_from, Symbol *p_target) {
	if (!p_target) return;
	roots_[&p_from].push_back(p_target);
	dirty_ = true;
}

void WorkerEffects::forget(Unit &p_file) {
	if (roots_.erase(&p_file) || read_.count(&p_file)) dirty_ = true;
	summaries_.erase(&p_file);
}

namespace {
Symbol *member_of(Symbol *p_class, std::string_view p_name) {
	for (Symbol *s = p_class; s && s->klass; s = s->klass->base) {
		if (auto *member = find_in(s->klass->members, p_name)) return member;
	}
	return nullptr;
}
struct Body {
	Unit *unit;
	Node *node;
	Symbol *receiver; // Concrete class for a call on this, if its caller knows it.
};
} // namespace

void WorkerEffects::settle(Compilation &p_compilation) {
	if (!dirty_) return;
	dirty_ = false;
	for (auto *unit : reported_) unit->worker_errors.clear();
	reported_.clear();
	read_.clear();
	std::vector<Body> bodies;
	std::set<std::pair<Node *, Symbol *>> visited;
	std::set<std::pair<Unit *, uint32_t>> emitted;
	const auto usable = [&](Unit *unit) {
		if (!unit || unit->is_declaration || unit->removed) return false;
		read_.insert(unit);
		return !unit->broken && !unit->unchecked;
	};
	const auto method = [&](Unit *unit, FunctionDecl *fn, Symbol *receiver) {
		if (fn && fn->body) bodies.push_back({ unit, fn->body, receiver });
	};
	const auto construct = [&](Symbol *klass) {
		for (Symbol *base = klass; base && base->klass && usable(base->unit); base = base->klass->base) {
			if (auto *ctor = base->klass->constructor) method(ctor->unit, static_cast<FunctionDecl *>(ctor->node), klass);
			for (auto *member : static_cast<ClassDecl *>(base->node)->members) {
				if (member->kind != NodeKind::VarDecl) continue;
				auto *field = static_cast<VarDecl *>(member);
				if (field->modifiers.bits & Modifiers::Static) continue;
				for (const auto &item : field->declarators) if (item.initializer) bodies.push_back({ base->unit, item.initializer, klass });
			}
		}
	};
	for (const auto &[caller, roots] : roots_) {
		if (!usable(caller)) continue;
		for (auto *root : roots) {
			if (!usable(root->unit) || !root->node) continue;
			if (root->kind == SymbolKind::Class) {
				construct(root);
				if (auto *handler = member_of(root, "onMessage"); handler && handler->kind == SymbolKind::Method && usable(handler->unit)) {
					method(handler->unit, static_cast<FunctionDecl *>(handler->node), root);
				}
			} else {
				method(root->unit, static_cast<FunctionDecl *>(root->node), nullptr);
			}
		}
	}
	while (!bodies.empty()) {
		auto [unit, body, self] = bodies.back();
		bodies.pop_back();
		if (!visited.emplace(body, self).second) continue;
		auto &cache = summaries_[unit];
		auto [at, added] = cache.try_emplace(body);
		if (added) {
			at->second = worker_summary(p_compilation, body);
			++scans_;
		}
		const auto &summary = at->second;
		for (const auto &issue : summary.issues) {
			if (emitted.emplace(unit, issue.offset).second) {
				unit->worker_errors.push_back(issue);
				reported_.insert(unit);
			}
		}
		for (auto *fn : summary.immediate) method(unit, fn, self);
		for (const auto &edge : summary.edges) {
			auto *s = edge.symbol;
			if (!usable(s->unit)) continue;
			if (edge.use == WorkerEdge::Construct) {
				construct(s);
				continue;
			}
			auto *receiver = edge.receiver ? edge.receiver : s->owner;
			if (s->is_static()) receiver = nullptr;
			else if (edge.on_this && self) receiver = self;
			if (receiver && edge.on_this && self && !(s->modifiers & Modifiers::Private)) {
				if (auto *override = member_of(receiver, s->name); override && override->kind == s->kind && usable(override->unit)) s = override;
			}
			if (edge.use == WorkerEdge::Get || edge.use == WorkerEdge::Set) {
				auto *fn = edge.use == WorkerEdge::Get ? s->getter : s->setter;
				if (fn && fn->symbol && usable(fn->symbol->unit)) method(fn->symbol->unit, fn, receiver);
			} else if (s->node && s->node->kind == NodeKind::FunctionDecl) {
				method(s->unit, static_cast<FunctionDecl *>(s->node), receiver);
			}
		}
	}
}

void Compilation::worker_root(Unit &p_unit, Symbol *p_target) {
	if (!worker_effects_) worker_effects_ = std::make_unique<WorkerEffects>();
	worker_effects_->root(p_unit, p_target);
}

void Compilation::forget_worker_effects(Unit &p_unit) {
	if (worker_effects_) worker_effects_->forget(p_unit);
}

void Compilation::settle_worker_effects() {
	if (worker_effects_) worker_effects_->settle(*this);
}

} // namespace kas3
