#include "source_debugger.h"
#include "language.h"

#if defined(__EMSCRIPTEN__) || (!defined(KAS3_MOBILE_SOURCE_DEBUGGER) && (defined(IOS_ENABLED) || defined(__ANDROID__) || defined(KAS3_RUNTIME_ONLY)))
// These targets use the runtime diagnostics and do not link the desktop statement hook or its inspector.
using namespace godot;
namespace kas3 {
bool source_debug_enabled() { return false; }
std::shared_ptr<vm::WorkerDebugger> make_worker_debugger(const ir::Module &) { return {}; }
void poll_worker_debugger(bool) {}
void attach_source_debugger(vm::Interpreter &) {}
} // namespace kas3

String AS3Language::_debug_get_error() const { return {}; }
int32_t AS3Language::_debug_get_stack_level_count() const { return 0; }
int32_t AS3Language::_debug_get_stack_level_line(int32_t) const { return 0; }
String AS3Language::_debug_get_stack_level_function(int32_t) const { return {}; }
String AS3Language::_debug_get_stack_level_source(int32_t) const { return {}; }
Dictionary AS3Language::_debug_get_stack_level_locals(int32_t, int32_t, int32_t) { return {}; }
Dictionary AS3Language::_debug_get_stack_level_members(int32_t, int32_t, int32_t) { return {}; }
Dictionary AS3Language::_debug_get_globals(int32_t, int32_t) { return {}; }
String AS3Language::_debug_parse_stack_level_expression(int32_t, const String &, int32_t, int32_t) { return {}; }
TypedArray<Dictionary> AS3Language::_debug_get_current_stack_info() { return {}; }

#else
#include "sources.h"
#include "worker_inspector.h"
#include "debug_inspect.h"
#include "debug_native_value.h"
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include "async_debug.h"
#include "async_protocol.h"
#include "fields.h"

#include <sstream>
#include <thread>
#include "source_function.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>

using namespace godot;

namespace kas3 {

bool source_debug_enabled() {
	if (Engine::get_singleton()->is_editor_hint() || !EngineDebugger::get_singleton()->is_active()) return false;
#if defined(KAS3_MOBILE_SOURCE_DEBUGGER)
	return OS::get_singleton()->is_debug_build() && FileAccess::file_exists(MOBILE_DEBUG_MODULE);
#else
	return (OS::get_singleton()->get_cmdline_user_args().has("--kas3-debug") ||
			 OS::get_singleton()->get_environment("KAS3_DEBUG") == "1" ||
			 static_cast<bool>(ProjectSettings::get_singleton()->get_setting("actionscript/debugger/enabled", false))) &&
			DirAccess::dir_exists_absolute(ProjectSettings::get_singleton()->globalize_path(scripts_root()));
#endif
}

namespace {

String text(std::string_view p_name) {
	return String::utf8(p_name.data(), static_cast<int64_t>(p_name.size()));
}

struct Step {
	bool pending = false;
	int mode = 0; // Godot uses -1 for Into, 0 for Over and 1 for Out.
	size_t depth = 0;
	vm::Object *activation = nullptr;
};

struct DebugSession {
	vm::Interpreter &vm;
	std::vector<StringName> files;
	std::vector<size_t> frames; // The visible source frames, innermost first, only while paused.
	Step step;
	WorkerBreakpoints *worker = nullptr;
	const std::atomic<bool> *shutdown = nullptr;
	const uint64_t *request = nullptr;
	uint64_t stepped_request = 0;
	std::thread::id thread;
	InspectIdentities *identities = nullptr;

	explicit DebugSession(vm::Interpreter &p_vm, WorkerBreakpoints *p_worker = nullptr,
			const std::atomic<bool> *p_shutdown = nullptr, const uint64_t *p_request = nullptr) :
			vm(p_vm), worker(p_worker), shutdown(p_shutdown), request(p_request) {
		if (worker) return;
		for (const auto &file : vm.module().files) files.emplace_back(text(file));
	}

	~DebugSession() { clear_step(); }

	void clear_step() {
		if (step.activation) vm.release_object(step.activation);
		step = {};
	}

	void begin_step(int p_mode) {
		step.pending = true;
		step.mode = p_mode;
		step.depth = vm.depth();
		for (size_t i = vm.depth(); i-- > 0;) {
			if (auto *task = vm::AsyncDebug(vm).activation_at(i)) {
				vm::retain(task); // A recycled frame must never inherit an earlier invocation's step.
				step.activation = task;
				step.depth = vm.depth() - 1 - i;
				return;
			}
		}
	}

	bool reached() const {
		if (!step.pending) return false;
		size_t depth = vm.depth();
		if (step.activation) {
			for (size_t i = depth; i-- > 0;) {
				if (vm::AsyncDebug(vm).activation_at(i) == step.activation) {
					const size_t above = depth - 1 - i;
					return step.mode < 0 || (step.mode == 0 && above <= step.depth) || (step.mode > 0 && above < step.depth);
				}
			}
			return vm::AsyncDebug(vm).returned(step.activation, step.mode > 0);
		}
		return step.mode < 0 || (step.mode == 0 && depth <= step.depth) || (step.mode > 0 && depth < step.depth);
	}
};

// Godot requests stack data synchronously from script_debug(), on the stopped VM's thread.
thread_local DebugSession *paused = nullptr;

void visible_frames(DebugSession &p_session) {
	ir::SourceStack stack;
	for (size_t i = p_session.vm.depth(); i-- > 0;) {
		if (stack.shows(p_session.vm.function_at(i).name)) p_session.frames.push_back(i);
	}
}

void inspect(DebugSession &p_session) {
	p_session.clear_step();
	visible_frames(p_session);
	InspectIdentities identities(p_session.vm);
	p_session.identities = &identities;
	paused = &p_session;
	const auto next = source_break();
	p_session.identities = nullptr;
	paused = nullptr;
	p_session.frames.clear();
	if (next) p_session.begin_step(*next);
}

std::unique_ptr<WorkerStopView> capture_worker(void *p_data) {
	auto &session = *static_cast<DebugSession *>(p_data);
	auto view = std::make_unique<WorkerInspector>();
	visible_frames(session);
	paused = &session;
	auto *language = AS3Language::singleton;
	for (int32_t i = 0; i < language->_debug_get_stack_level_count(); ++i) {
		view->frames.push_back({ language->_debug_get_stack_level_source(i), language->_debug_get_stack_level_function(i),
				language->_debug_get_stack_level_line(i), language->_debug_get_stack_level_locals(i, 0, 0), language->_debug_get_stack_level_members(i, 0, 0) });
	}
	auto &vm = session.vm;
	view->inspect = [&vm, frames = session.frames, ids = session.identities](const Dictionary &p_req) -> Dictionary {
		const int64_t i = p_req.get("frame", -1);
		if (i < 0 || static_cast<size_t>(i) >= frames.size()) return {};
		return inspect_values(vm, frames[i], *ids, p_req);
	};
	view->globals = language->_debug_get_globals(0, 0);
	view->stepping = session.step.pending;
	paused = nullptr;
	session.frames.clear();
	return view;
}

bool worker_statement(vm::Interpreter &p_vm, void *p_data) {
	auto &session = *static_cast<DebugSession *>(p_data);
	if (session.shutdown->load(std::memory_order_acquire)) return false;
	if (session.step.pending && session.stepped_request != *session.request) session.clear_step();
	const auto top = p_vm.depth() - 1;
	if (session.worker->matches(p_vm.function_at(top).file, p_vm.line_at(top)) || session.reached()) {
		session.thread = std::this_thread::get_id();
		InspectIdentities identities(p_vm);
		session.identities = &identities;
		const auto next = session.worker->park(capture_worker, &session, *session.shutdown);
		session.identities = nullptr;
		session.clear_step();
		if (next) {
			session.begin_step(*next);
			session.stepped_request = *session.request;
		}
		return !session.shutdown->load(std::memory_order_acquire);
	}
	return true;
}

bool statement(vm::Interpreter &p_vm, void *p_data) {
	auto &session = *static_cast<DebugSession *>(p_data);
	if (paused || WorkerInspector::visible()) return true;
	poll_worker_debugger(); // Also serve workers when owner AS3 is busy polling its mailbox.
	const auto top = p_vm.depth() - 1;
	const auto &fn = p_vm.function_at(top);
	auto &engine = *EngineDebugger::get_singleton();
	if (fn.file < session.files.size()) {
		const int line = p_vm.line_at(top);
		const bool user_break = !engine.is_skipping_breakpoints() && engine.is_breakpoint(line, session.files[fn.file]);
		if (user_break || session.reached() || (engine.get_lines_left() > 0 && engine.get_depth() <= 0)) inspect(session);
	}
	engine.line_poll();
	return true;
}

std::optional<size_t> frame_at(int32_t p_level) {
	if (!paused || p_level < 0 || static_cast<size_t>(p_level) >= paused->frames.size()) return {};
	return paused->frames[static_cast<size_t>(p_level)];
}

Variant debug_value(vm::Slot p_value, ir::Kind p_kind) {
	vm::Object *object = nullptr;
	if (p_kind == ir::Kind::Obj) {
		object = static_cast<vm::Object *>(p_value.p);
	} else if (p_kind == ir::Kind::Any && vm::any::tag(p_value) == vm::AnyTag::Object) {
		object = static_cast<vm::Object *>(vm::any::pointer(p_value));
	}
	// Inspect identity without running AS3 getters or walking a possibly cyclic object graph.
	if (object) return "<" + text(paused->vm.module().classes[object->klass].name) + ">";
	return to_variant(p_kind, p_value);
}

Dictionary variables(size_t p_frame, bool p_members) {
	PackedStringArray names;
	Array values;
	vm::Slot value{};
	ir::Kind kind;
	auto &vm = paused->vm;
	if (p_members) {
		if (vm.local_at(p_frame, "this", &value, &kind) && kind == ir::Kind::Obj && value.p) {
			auto *owner = static_cast<vm::Object *>(value.p);
			const auto &klass = vm.module().classes[owner->klass];
			for (uint32_t i = !klass.native_base.empty(); i < klass.fields.size(); ++i) {
				names.push_back(text(klass.fields[i].name));
				values.push_back(debug_value(vm::field(klass, owner, i), klass.fields[i].kind));
			}
		}
	} else {
		for (const auto &local : vm.function_at(p_frame).locals) {
			if (local.name != ir::async_protocol::DEBUG_GENERATOR && vm.local_at(p_frame, local.name, &value, &kind)) {
				names.push_back(text(local.name));
				values.push_back(debug_value(value, kind));
			}
		}
	}
	Dictionary result;
	result[p_members ? "members" : "locals"] = names;
	result["values"] = values;
	return result;
}

// Only these live-stop requests can use a VM register or a native object's engine property API.
int64_t stop_id = 0;

bool inspect_request(const String &p_command, const Array &p_data) {
	if (p_command != "request" || p_data.size() != 1 || p_data[0].get_type() != Variant::DICTIONARY) return false;
	const Dictionary req = p_data[0];
	Dictionary result;
	if (static_cast<int64_t>(req.get("stop", 0)) == stop_id) {
		if (const auto *view = WorkerInspector::visible()) {
			view->borrow([&]() { result = view->inspect(req); });
		} else if (const auto at = frame_at(req.get("frame", -1))) {
			result = inspect_values(paused->vm, *at, *paused->identities, req);
		}
	}
	if (result.is_empty()) {
		result["ok"] = false;
		result["error"] = "This AS3 frame is no longer paused.";
	}
	result["id"] = req.get("id", 0);
	EngineDebugger::get_singleton()->send_message("kas3_inspect:result", Array::make(result));
	return true;
}
} // namespace

void begin_inspection() {
	auto *engine = EngineDebugger::get_singleton();
	engine->register_message_capture("kas3_inspect", callable_mp_static(&inspect_request));
	Dictionary ready;
	ready["stop"] = ++stop_id;
	engine->send_message("kas3_inspect:ready", Array::make(ready));
}

void end_inspection() {
	clear_inspect_properties();
	EngineDebugger::get_singleton()->unregister_message_capture("kas3_inspect");
}

void attach_worker_source_debugger(vm::Interpreter &p_vm, WorkerBreakpoints &p_worker, const std::atomic<bool> &p_shutdown, const uint64_t &p_request) {
	p_vm.set_owned_statement_hook(worker_statement, std::make_shared<DebugSession>(p_vm, &p_worker, &p_shutdown, &p_request));
}

void attach_source_debugger(vm::Interpreter &p_vm) {
	p_vm.set_owned_statement_hook(statement, std::make_shared<DebugSession>(p_vm));
}

} // namespace kas3

using namespace kas3;

String AS3Language::_debug_get_error() const { return WorkerInspector::visible() || paused ? "Breakpoint" : ""; }
int32_t AS3Language::_debug_get_stack_level_count() const {
	if (auto *view = WorkerInspector::visible()) return static_cast<int32_t>(view->frames.size());
	return paused ? static_cast<int32_t>(paused->frames.size()) : 0;
}

int32_t AS3Language::_debug_get_stack_level_line(int32_t p_level) const {
	if (auto *view = WorkerInspector::visible()) {
		const auto *frame = view->frame(p_level);
		return frame ? frame->line : 0;
	}
	const auto index = frame_at(p_level);
	return index ? paused->vm.line_at(*index) : 0;
}

String AS3Language::_debug_get_stack_level_function(int32_t p_level) const {
	if (auto *view = WorkerInspector::visible()) {
		const auto *frame = view->frame(p_level);
		return frame ? frame->function : String();
	}
	const auto index = frame_at(p_level);
	return index ? text(ir::source_function(paused->vm.function_at(*index).name)) : String();
}

String AS3Language::_debug_get_stack_level_source(int32_t p_level) const {
	if (auto *view = WorkerInspector::visible()) {
		const auto *frame = view->frame(p_level);
		return frame ? frame->source : String();
	}
	const auto index = frame_at(p_level);
	if (!index) return {};
	const auto file = paused->vm.function_at(*index).file;
	const auto &files = paused->vm.module().files;
	return file < files.size() ? text(files[file]) : String();
}

Dictionary AS3Language::_debug_get_stack_level_locals(int32_t p_level, int32_t, int32_t) {
	if (auto *view = WorkerInspector::visible()) {
		const auto *frame = view->frame(p_level);
		return frame ? frame->locals : Dictionary();
	}
	const auto index = frame_at(p_level);
	return index ? variables(*index, false) : Dictionary();
}

Dictionary AS3Language::_debug_get_stack_level_members(int32_t p_level, int32_t, int32_t) {
	if (auto *view = WorkerInspector::visible()) {
		const auto *frame = view->frame(p_level);
		return frame ? frame->members : Dictionary();
	}
	const auto index = frame_at(p_level);
	return index ? variables(*index, true) : Dictionary();
}

Dictionary AS3Language::_debug_get_globals(int32_t, int32_t) {
	if (auto *view = WorkerInspector::visible()) return view->globals;
	if (!paused) return {};
	if (paused->worker) {
		std::ostringstream thread;
		thread << paused->thread;
		Dictionary result;
		result["globals"] = PackedStringArray({ "Worker thread" });
		result["values"] = Array::make(text(thread.str()));
		return result;
	}
	Array tasks;
	constexpr std::string_view prefix = ir::async_protocol::DEBUG_LOCAL;
	for (const auto &wait : vm::AsyncDebug(paused->vm).suspended()) {
		Dictionary task, locals;
		const auto &klass = paused->vm.module().classes[wait.frame->klass];
		for (uint32_t i = 0; i < klass.fields.size(); ++i) {
			const auto &field = klass.fields[i];
			std::string_view name = field.name;
			if (name.substr(0, prefix.size()) == prefix) {
				locals[text(name.substr(prefix.size()))] = debug_value(vm::field(klass, wait.frame, i), field.kind);
			}
		}
		task["wait"] = text(wait.description);
		task["locals"] = locals;
		tasks.push_back(task);
	}
	Dictionary result;
	result["globals"] = PackedStringArray({ "Suspended tasks" });
	result["values"] = Array::make(tasks);
	return result;
}

String AS3Language::_debug_parse_stack_level_expression(int32_t p_level, const String &p_expr, int32_t, int32_t) {
	if (auto *view = WorkerInspector::visible()) return view->value(p_level, p_expr);
	const auto index = frame_at(p_level);
	if (!index) return {};
	const String expression = p_expr.strip_edges();
	const bool member = expression.begins_with("this.");
	const CharString key = (member ? expression.substr(5) : expression).utf8();
	const std::string_view name(key.get_data(), static_cast<size_t>(key.length()));
	vm::Slot value{};
	ir::Kind kind;
	auto &vm = paused->vm;
	if (!member && vm.local_at(*index, name, &value, &kind)) return debug_value(value, kind).stringify();
	if (vm.local_at(*index, "this", &value, &kind) && kind == ir::Kind::Obj && value.p &&
			vm.get_field(static_cast<vm::Object *>(value.p), name, &value, &kind)) {
		return debug_value(value, kind).stringify();
	}
	return {};
}

TypedArray<Dictionary> AS3Language::_debug_get_current_stack_info() {
	TypedArray<Dictionary> result;
	for (int32_t i = 0; i < _debug_get_stack_level_count(); ++i) {
		Dictionary frame;
		frame["file"] = _debug_get_stack_level_source(i);
		frame["func"] = _debug_get_stack_level_function(i);
		frame["line"] = _debug_get_stack_level_line(i);
		result.push_back(frame);
	}
	return result;
}
#endif
