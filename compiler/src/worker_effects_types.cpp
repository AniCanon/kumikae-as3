#include "worker_effects.h"

namespace kas3 {

bool WorkerEffectTypes::replace(Unit &p_file) {
	std::vector<Link> links;
	for (auto *klass : p_file.classes) {
		if (klass->klass->base) links.emplace_back(klass->klass->base, klass);
		for (auto *iface : klass->klass->interfaces) if (iface) links.emplace_back(iface, klass);
	}
	auto stored = parents_.find(&p_file);
	if (stored != parents_.end() && stored->second == links) return false;
	bool relevant = false;
	if (stored != parents_.end()) {
		for (const auto &[base, child] : stored->second) {
			relevant |= watched_.count(base) != 0;
			auto found = children_.find(base);
			if (found != children_.end()) {
				found->second.erase(child);
				if (found->second.empty()) children_.erase(found);
			}
		}
		parents_.erase(stored);
	}
	for (const auto &[base, child] : links) {
		relevant |= watched_.count(base) != 0;
		children_[base].insert(child);
	}
	if (!links.empty()) parents_.emplace(&p_file, std::move(links));
	return relevant;
}

bool WorkerEffectTypes::refresh() {
	bool relevant = false;
	for (auto *unit : changed_) relevant |= replace(*unit);
	changed_.clear();
	return relevant;
}

std::vector<Symbol *> WorkerEffectTypes::receivers(Compilation &p_compilation, const WorkerEdge &p_edge, Symbol *p_self) {
	const auto *s = p_edge.symbol;
	if (!s->is_instance_member()) return { nullptr };
	if ((p_edge.on_this || p_edge.super) && p_self) return { p_self };
	auto *receiver = p_edge.receiver ? p_edge.receiver : s->owner;
	if (p_edge.exact || (receiver->modifiers & Modifiers::Final)) return { receiver };
	if (!indexed_) {
		for (auto *unit : p_compilation.files()) if (!unit->is_declaration) replace(*unit);
		indexed_ = true;
	}
	std::vector<Symbol *> pending{ receiver }, result;
	std::unordered_set<Symbol *> seen;
	while (!pending.empty()) {
		auto *candidate = pending.back();
		pending.pop_back();
		if (!seen.insert(candidate).second) continue;
		watched_.insert(candidate);
		if (candidate->kind == SymbolKind::Class) result.push_back(candidate);
		auto found = children_.find(candidate);
		if (found != children_.end()) pending.insert(pending.end(), found->second.begin(), found->second.end());
	}
	return result;
}

} // namespace kas3
