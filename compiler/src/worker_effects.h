// Worker code reachable from the program's typed launch sites. Summaries depend only on the annotations
// of one checked body; an edit to an unrelated file never walks that body again.
#pragma once

#include "names.h"

#include <unordered_set>

namespace kas3 {

struct WorkerEdge {
	enum Use { Call, Get, Set, Construct };
	Symbol *symbol;
	Use use;
	bool on_this = false;
	Symbol *receiver = nullptr;
	bool exact = false; // An explicit super call or a freshly constructed receiver.
	bool super = false;
};
struct WorkerSummary {
	std::vector<WorkerEdge> edges;
	std::vector<FunctionDecl *> immediate;
	std::vector<Diagnostic> issues;
};
WorkerSummary worker_summary(Compilation &p_compilation, Node *p_body);

// Direct subclasses and implementers of types an external virtual call may receive. Built only if
// worker code has such a call. Declaration edits replace the links contributed by that single file.
class WorkerEffectTypes {
	using Link = std::pair<Symbol *, Symbol *>;
	std::unordered_map<Unit *, std::vector<Link>> parents_;
	std::unordered_map<Symbol *, std::unordered_set<Symbol *>> children_;
	std::unordered_set<Symbol *> watched_;
	std::unordered_set<Unit *> changed_;
	bool indexed_ = false;
	bool replace(Unit &p_file);

public:
	void changed(Unit &p_file) { if (indexed_) changed_.insert(&p_file); }
	bool refresh();
	void begin() { watched_.clear(); }
	std::vector<Symbol *> receivers(Compilation &p_compilation, const WorkerEdge &p_edge, Symbol *p_self);
};

class WorkerEffects {
	WorkerEffectTypes types_;
	std::unordered_map<Unit *, std::vector<Symbol *>> roots_;
	std::unordered_map<Unit *, std::unordered_map<Node *, WorkerSummary>> summaries_;
	std::unordered_set<Unit *> read_, reported_;
	bool dirty_ = false;
	size_t scans_ = 0;

public:
	size_t scans() const { return scans_; }
	void root(Unit &p_from, Symbol *p_target);
	void forget(Unit &p_file, bool p_declarations);
	void settle(Compilation &p_compilation);
};

} // namespace kas3
