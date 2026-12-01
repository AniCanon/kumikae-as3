#if !defined(__EMSCRIPTEN__) && (defined(KAS3_MOBILE_SOURCE_DEBUGGER) || (!defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(KAS3_RUNTIME_ONLY)))
#include "worker_inspector.h"
#include "debug_inspect.h"
#include "language.h"

#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/os.hpp>

namespace kas3 {
namespace {
thread_local const WorkerInspector *current = nullptr;
bool showing = false;
bool disconnected = false; // Only the game thread talks to Godot’s debugger.
}

bool source_break_open() { return showing; }

bool source_break_available() {
	return !disconnected && godot::EngineDebugger::get_singleton()->is_active();
}

std::optional<int> source_break() {
	auto &engine = *godot::EngineDebugger::get_singleton();
	if (!source_break_available() || engine.is_skipping_breakpoints()) return {};
	// Godot’s remote core writes -1 on Continue or 1 on Step. If the peer disconnects during
	// a stop it returns without a command and keeps its debugger singleton alive.
	constexpr int no_command = -2;
	const bool remote = engine.has_capture("core");
	engine.set_lines_left(remote ? no_command : -1);
	engine.set_depth(-1);
	showing = true;
	// Only a peer that requested the live inspection protocol understands its ready/result messages.
	const bool inspection = remote && godot::OS::get_singleton()->get_cmdline_user_args().has("--kas3-inspect");
	if (inspection) begin_inspection();
	engine.script_debug(AS3Language::singleton, true, false);
	if (inspection) end_inspection();
	showing = false;
	std::optional<int> next;
	if (remote && engine.get_lines_left() == no_command) disconnected = true;
	if (engine.get_lines_left() > 0) {
		next = engine.get_depth();
	}
	engine.set_lines_left(-1);
	engine.set_depth(-1);
	return next;
}

const WorkerInspector *WorkerInspector::visible() { return current; }

std::optional<int> WorkerInspector::show() {
	// A breakpoint can be removed (including by Quit) while this worker waits behind another.
	if (!stepping && (frames.empty() || !godot::EngineDebugger::get_singleton()->is_breakpoint(frames.front().line, frames.front().source))) return {};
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
