// Check statically reachable worker code after all source bodies and virtual tables have been lowered.
// Calls selected dynamically still encounter the worker interpreter's restricted host at runtime.
#include "../godot/worker_api.h"
#include "lowerer.h"
#include "ir_reach.h"

#include <set>

namespace kas3 {
namespace ir {

namespace {

std::string unsafe_operation(const Module &p_module, const Instruction &p_in) {
	switch (p_in.op) {
		case Op::GetGlobal: case Op::SetGlobal: {
			const auto &global = p_module.globals[p_in.op == Op::GetGlobal ? p_in.b : p_in.a];
			if (!global.is_const) return "access mutable global '" + global.name + "'";
			if (is_held(global.kind) && global.kind != Kind::Str) return "access shared constant '" + global.name + "'";
			break;
		}
		case Op::HostSingleton:
			if (worker_api::contains(worker_api::singletons, p_module.engine_names[p_in.b].name)) break;
			return "access Godot singleton '" + p_module.engine_names[p_in.b].name + "'";
		case Op::OwnerOf: case Op::HostBind: case Op::HostBindMethod:
			return "access a scene object or bind a Godot callback";
		case Op::HostNew:
			if (p_module.engine_names[p_in.b].name == "Node") return "construct a Godot Node";
			break;
		case Op::ParallelEach: case Op::ParallelEachAsync: case Op::WorkerOpen: case Op::TaskRun:
			return "start another worker";
		case Op::TaskSignalWait: case Op::TaskWait: case Op::TaskWaitScoped: case Op::TaskDelay: case Op::TaskSignal:
			return "suspend or await on a worker";
		default:
			break;
	}
	return {};
}

} // namespace

void Lowerer::check_worker_code() {
	std::set<std::pair<uint32_t, uint32_t>> seen;
	std::set<std::pair<uint32_t, uint32_t>> reported;
	while (!worker_roots_.empty()) {
		const auto root = worker_roots_.back();
		worker_roots_.pop_back();
		if (root.first >= module_.functions.size() || !seen.insert(root).second) continue;
		const Function &fn = module_.functions[root.first];
		for (uint32_t pc = 0; pc < fn.code.size(); ++pc) {
			const Instruction &in = fn.code[pc];
			const auto problem = unsafe_operation(module_, in);
			if (!problem.empty() && reported.emplace(fn.file, in.position).second) {
				for (auto &unit : compilation_.units()) {
					if (unit.source.path() == module_.files[fn.file]) {
						unit.diagnostics.error(in.position, "worker code cannot " + problem);
						failed_ = true;
						break;
					}
				}
			}
			each_called(module_, fn, pc, root.second, [&](uint32_t target, uint32_t klass, bool) {
				worker_roots_.emplace_back(target, klass);
			});
		}
	}
}

} // namespace ir
} // namespace kas3
