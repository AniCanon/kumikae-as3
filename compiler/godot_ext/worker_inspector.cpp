#if !defined(__EMSCRIPTEN__) && (defined(KAS3_MOBILE_SOURCE_DEBUGGER) || (!defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(KAS3_RUNTIME_ONLY)))
#include "worker_inspector.h"
#include "language.h"

#include <godot_cpp/classes/engine_debugger.hpp>

namespace kas3 {
namespace {
thread_local const WorkerInspector *current = nullptr;
}

std::optional<int> source_break() {
	auto &engine = *godot::EngineDebugger::get_singleton();
	if (!engine.is_active()) return {};
	engine.set_lines_left(-1);
	engine.set_depth(-1);
	engine.script_debug(AS3Language::singleton, true, false);
	std::optional<int> next;
	if (engine.get_lines_left() > 0) {
		next = engine.get_depth();
		engine.set_lines_left(-1);
		engine.set_depth(-1);
	}
	return next;
}

const WorkerInspector *WorkerInspector::visible() { return current; }

std::optional<int> WorkerInspector::show() {
	current = this;
	const auto next = source_break();
	current = nullptr;
	return next;
}

const WorkerFrame *WorkerInspector::frame(int32_t p_level) const {
	return p_level >= 0 && static_cast<size_t>(p_level) < frames.size() ? &frames[p_level] : nullptr;
}

godot::String WorkerInspector::value(int32_t p_level, const godot::String &p_expr) const {
	const auto *at = frame(p_level);
	if (!at) return {};
	const auto expr = p_expr.strip_edges();
	const bool member = expr.begins_with("this.");
	const auto name = member ? expr.substr(5) : expr;
	for (auto fields : { false, true }) {
		if (member && !fields) continue;
		const auto &vars = fields ? at->members : at->locals;
		const godot::PackedStringArray names = vars[fields ? "members" : "locals"];
		const auto i = names.find(name);
		if (i >= 0) return godot::Array(vars["values"])[i].stringify();
	}
	return {};
}

} // namespace kas3
#endif
