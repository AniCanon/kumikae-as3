#include "source_debugger.h"
#include "language.h"

#if defined(__EMSCRIPTEN__) || (!defined(KAS3_MOBILE_SOURCE_DEBUGGER) && (defined(IOS_ENABLED) || defined(__ANDROID__) || defined(KAS3_RUNTIME_ONLY)))
// These targets use the runtime diagnostics and do not link the desktop statement hook or its inspector.
using namespace godot;
namespace kas3 {
bool source_debug_enabled() { return false; }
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

#include "async_debug.h"
#include "async_protocol.h"
#include "fields.h"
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

	explicit DebugSession(vm::Interpreter &p_vm) : vm(p_vm) {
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

bool statement(vm::Interpreter &p_vm, void *p_data) {
	auto &session = *static_cast<DebugSession *>(p_data);
	if (paused) return true;
	const auto top = p_vm.depth() - 1;
	const auto &fn = p_vm.function_at(top);
	auto &engine = *EngineDebugger::get_singleton();
	if (fn.file < session.files.size()) {
		const int line = p_vm.line_at(top);
		const bool user_break = !engine.is_skipping_breakpoints() && engine.is_breakpoint(line, session.files[fn.file]);
		if (user_break || session.reached() || (engine.get_lines_left() > 0 && engine.get_depth() <= 0)) {
			session.clear_step();
			ir::SourceStack stack;
			for (size_t i = p_vm.depth(); i-- > 0;) {
				if (stack.shows(p_vm.function_at(i).name)) session.frames.push_back(i);
			}
			engine.set_lines_left(-1);
			engine.set_depth(-1);
			paused = &session;
			engine.script_debug(AS3Language::singleton, true, false);
			paused = nullptr;
			session.frames.clear();
			if (engine.get_lines_left() > 0) {
				session.begin_step(engine.get_depth());
				// A Godot callback or another task can run while the selected activation awaits.
				engine.set_lines_left(-1);
				engine.set_depth(-1);
			}
		}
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

} // namespace

void attach_source_debugger(vm::Interpreter &p_vm) {
	p_vm.set_owned_statement_hook(statement, std::make_shared<DebugSession>(p_vm));
}

} // namespace kas3

using namespace kas3;

String AS3Language::_debug_get_error() const { return paused ? "Breakpoint" : ""; }
int32_t AS3Language::_debug_get_stack_level_count() const { return paused ? static_cast<int32_t>(paused->frames.size()) : 0; }

int32_t AS3Language::_debug_get_stack_level_line(int32_t p_level) const {
	const auto index = frame_at(p_level);
	return index ? paused->vm.line_at(*index) : 0;
}

String AS3Language::_debug_get_stack_level_function(int32_t p_level) const {
	const auto index = frame_at(p_level);
	return index ? text(ir::source_function(paused->vm.function_at(*index).name)) : String();
}

String AS3Language::_debug_get_stack_level_source(int32_t p_level) const {
	const auto index = frame_at(p_level);
	if (!index) return {};
	const auto file = paused->vm.function_at(*index).file;
	return file < paused->files.size() ? String(paused->files[file]) : String();
}

Dictionary AS3Language::_debug_get_stack_level_locals(int32_t p_level, int32_t, int32_t) {
	const auto index = frame_at(p_level);
	return index ? variables(*index, false) : Dictionary();
}

Dictionary AS3Language::_debug_get_stack_level_members(int32_t p_level, int32_t, int32_t) {
	const auto index = frame_at(p_level);
	return index ? variables(*index, true) : Dictionary();
}

Dictionary AS3Language::_debug_get_globals(int32_t, int32_t) {
	if (!paused) return {};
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
