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
};
struct WorkerSummary {
	std::vector<WorkerEdge> edges;
	std::vector<FunctionDecl *> immediate;
	std::vector<Diagnostic> issues;
};
WorkerSummary worker_summary(Compilation &p_compilation, Node *p_body);

class WorkerEffects {
	std::unordered_map<Unit *, std::vector<Symbol *>> roots_;
	std::unordered_map<Unit *, std::unordered_map<Node *, WorkerSummary>> summaries_;
	std::unordered_set<Unit *> read_, reported_;
	bool dirty_ = false;
	size_t scans_ = 0;

public:
	size_t scans() const { return scans_; }
	void root(Unit &p_from, Symbol *p_target);
	void forget(Unit &p_file);
	void settle(Compilation &p_compilation);
};

} // namespace kas3
