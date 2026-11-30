#include "program.h"
#include "source_debugger.h"

#include "callable.h"
#include "instance.h"
#include "ir_binary.h"
#include "play_build.h"
#include "script.h"
#include "sources.h"
#include "web_reload.h"
#include "web_source_debug.h"

#if !defined(KAS3_RUNTIME_ONLY)
#include "builtins.h"
#include "lower.h"
#include "names.h"
#endif

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>

#include <unordered_map>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <mutex>
#include <thread>
#include <vector>

using namespace godot;

namespace kas3 {

static Project *program = nullptr;
uint64_t Project::loads_ = 0;
static const uint64_t WATCH_MILLIS = 200; // Between looks at the scripts.
static uint64_t looks = 0;
#if !defined(KAS3_RUNTIME_ONLY)
static bool watching = false;
#endif

struct ModuleSnapshot {
	std::mutex lock;
	std::shared_ptr<const ir::Module> module;
};

static ModuleSnapshot &module_snapshot_state() {
	static ModuleSnapshot *state = new ModuleSnapshot();
	return *state;
}

static void publish_module(std::shared_ptr<const ir::Module> p_module) {
	ModuleSnapshot &state = module_snapshot_state();
	const std::lock_guard<std::mutex> held(state.lock);
	state.module = std::move(p_module);
}

std::shared_ptr<const ir::Module> Project::module_snapshot() {
	ModuleSnapshot &state = module_snapshot_state();
	const std::lock_guard<std::mutex> held(state.lock);
	return state.module;
}

static void stop_watching() {
#if !defined(KAS3_RUNTIME_ONLY)
	if (!watching) {
		return;
	}
	watching = false;
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (tree && tree->is_connected("process_frame", callable_mp_static(&Project::watch))) {
		tree->disconnect("process_frame", callable_mp_static(&Project::watch));
	}
#endif
}

uint64_t Project::watch_looks() {
	return looks;
}

void Project::before_shutdown() {
	stop_watching();
	forget_restart();
	play::finish();
	forget_scenes();
	free_instances_freed_elsewhere();
	free_detached();
	if (program && program->valid()) {
		program->interpreter().stop_workers();
		release_listeners();
		program->interpreter().clear_globals();
		program->interpreter().collect(); // Loops holding Godot's objects go while Godot can free them.
	}
}

static bool load_precompiled(ir::Module *r_module, std::string *r_error, const char *p_path = PRECOMPILED_MODULE) {
	if (!FileAccess::file_exists(p_path)) {
		*r_error = std::string("precompiled module ") + p_path + " is missing from the export";
		return false;
	}
	const PackedByteArray bytes = FileAccess::get_file_as_bytes(p_path);
	const std::optional<std::string> err = ir::read_binary(bytes.ptr(), static_cast<size_t>(bytes.size()), r_module);
	if (err) {
		*r_error = *err;
		return false;
	}
	return true;
}

#if !defined(KAS3_RUNTIME_ONLY)
// Compiles every script of the project. False, with what is wrong, if they do not compile.
static bool compile_project(ir::Module *r_module, std::string *r_errors, size_t *r_count = nullptr) {
	const String root = scripts_root();
	std::vector<std::string> files;
	collect_scripts(root, files);
	std::vector<std::string> extra;
	collect_test_sources(extra);
	std::sort(extra.begin(), extra.end());
	extra.erase(std::unique(extra.begin(), extra.end()), extra.end());
	if (r_count) {
		*r_count = files.size() + extra.size();
	}
	return compile_scripts(std::move(files), root, r_module, r_errors, extra, source_debug_enabled());
}

bool compile_scripts(std::vector<std::string> files, const String &root, ir::Module *r_module, std::string *r_errors,
		const std::vector<std::string> &extra, bool debug) {
	std::sort(files.begin(), files.end());
	Compilation compilation;
	compilation.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	for (const std::string &path : files) {
		const std::string res_path = project_path(path, root);
		if (const std::string *overridden = web_source_override(res_path)) {
			compilation.add(res_path, *overridden);
			continue;
		}
		// Read through Godot: in an exported game the project is inside a pack, not in a folder.
		const CharString source = FileAccess::get_file_as_string(String::utf8(path.c_str())).utf8();
		compilation.add(res_path, std::string(source.get_data(), (size_t)source.length()));
	}
	for (const std::string &path : extra) {
		const CharString source = FileAccess::get_file_as_string(String::utf8(path.c_str())).utf8();
		compilation.add(path, std::string(source.get_data(), (size_t)source.length()));
	}
	compilation.check();
	const bool lowered = !compilation.has_errors() && ir::lower(compilation, r_module, debug ? ir::LowerMode::DebugLibrary : ir::LowerMode::Library);
	if (!lowered || compilation.has_errors()) {
		*r_errors = compilation.format_diagnostics();
		return false;
	}
	const std::string warnings = compilation.format_diagnostics();
	if (!warnings.empty()) {
		UtilityFunctions::push_warning(String("ActionScript:\n") + String::utf8(warnings.c_str()));
	}
	return true;
}
#endif

static bool load_project_module(ir::Module *r_module, std::string *r_errors) {
#if defined(KAS3_MOBILE_SOURCE_DEBUGGER)
	// An opted-in debug export can also play while disconnected. Only an active debugger gets a statement hook.
	if (OS::get_singleton()->is_debug_build() && FileAccess::file_exists(MOBILE_DEBUG_MODULE)) {
		return load_precompiled(r_module, r_errors, MOBILE_DEBUG_MODULE);
	}
#endif
#if defined(KAS3_RUNTIME_ONLY)
	return load_precompiled(r_module, r_errors);
#else
	// Exported packs can carry a precompiled binary IR module to skip front-end compilation at startup.
	const bool local_folder = DirAccess::dir_exists_absolute(ProjectSettings::get_singleton()->globalize_path(scripts_root()));
	if (!local_folder && !has_web_source_overrides() && FileAccess::file_exists(PRECOMPILED_MODULE)) {
		return load_precompiled(r_module, r_errors);
	}
	return compile_project(r_module, r_errors);
#endif
}

// Flash stops a script that runs too long, after 15 seconds; so does this, after the project's setting
// `actionscript/limits/script_timeout_seconds` (0 for no limit), whichever way the scripts run. In
// milliseconds.
static uint32_t time_limit() {
	const double seconds = ProjectSettings::get_singleton()->get_setting("actionscript/limits/script_timeout_seconds",
			vm::Interpreter::FLASH_TIME_LIMIT / 1000.0);
	return seconds > 0 ? (uint32_t)std::min(seconds * 1000.0, 4.0e9) : 0;
}

// Where the scripts can be reloaded (a debug build: the watch, the debugger, reload_scripts()), what
// objects are constructed with is remembered, so that a reload can update them in place, whichever way the
// scripts run. An exported game pays nothing for it.
static bool remembers() {
#if defined(__EMSCRIPTEN__) && !defined(KAS3_RUNTIME_ONLY)
	return true;
#elif defined(KAS3_RUNTIME_ONLY)
	return false;
#else
	return OS::get_singleton()->is_debug_build();
#endif
}

static std::unique_ptr<vm::Interpreter> new_interpreter(const ir::Module &p_module, GodotHost &p_host) {
	p_host.new_program(); // What is worked out from here on is this program's.
	auto made = std::make_unique<vm::Interpreter>(p_module, p_host);
	made->set_time_limit(time_limit());
	if (source_debug_enabled()) attach_source_debugger(*made);
	if (remembers()) {
		made->remember_constructions();
	}
	return made;
}

// What the running scripts were compiled from, and what was found at the last look.
static uint64_t watch_loaded = 0;
static uint64_t watch_seen = 0;

Project &Project::get() {
	if (!program) {
		program = new Project();
	}
	if (program->loaded_) {
		return *program;
	}
	program->loaded_ = true;
	loads_++;
#if !defined(KAS3_RUNTIME_ONLY)
	// Taken before the scripts are read: an edit made from here on is one the game has not seen.
	watch_loaded = watch_seen = scripts_signature();
	refresh_scenes(); // What they are now: an edit from here on is read again.
#endif
	std::string errors;
	if (!load_project_module(program->module_.get(), &errors)) {
		program->load_error_ = errors;
		publish_module(nullptr);
		UtilityFunctions::push_error(String("ActionScript: the project's scripts have errors and were not loaded.\n") +
				String::utf8(errors.c_str()));
		return *program;
	}
	program->load_error_.clear();
	// A program library the project was given (named, or in its `bin`) before the one Play builds.
	const bool debug = source_debug_enabled();
	std::string library = debug ? "" : NativeProgram::path();
	if (!debug && library.empty() && !NativeProgram::linked()) {
		library = play::library_for(*program->module_);
	}
	if (!debug && (!library.empty() || NativeProgram::linked())) {
		std::string why;
		program->native_ = NativeProgram::load(library, *program->module_, program->host_, time_limit(), remembers(), &why);
		if (program->native_) {
			UtilityFunctions::print("ActionScript: the scripts run as native code.");
		} else {
			UtilityFunctions::push_warning(String("ActionScript: the program library ") + String::utf8(library.empty() ? "linked into the app" : library.c_str()) + " is not used (" +
					String::utf8(why.c_str()) + "): the interpreter runs the scripts.");
		}
	}
	if (!program->native_) {
		program->interpreter_ = new_interpreter(*program->module_, program->host_);
	}
	program->interpreter().set_worker_module({ program->module_, program->native_ ? program->native_->worker_library() : nullptr, {},
			debug ? make_worker_debugger(*program->module_) : nullptr });
	program->valid_ = program->interpreter().start();
	publish_module(program->valid_ ? program->module_ : nullptr);
#if !defined(KAS3_RUNTIME_ONLY)
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	if (!watching && tree && tree->get_root()) {
		watching = true;
		// Scripts are watched where a person can edit them: a project in a folder, run for development.
		if (OS::get_singleton()->is_debug_build() && DirAccess::dir_exists_absolute(ProjectSettings::get_singleton()->globalize_path(scripts_root()))) {
			tree->connect("process_frame", callable_mp_static(&Project::watch));
		}
	}
#endif
	return *program;
}

// How much the cycle collector looks at in a frame: objects and references. Most steps take 0.03 to 0.15
// ms; one that looks at a vector of 100,000 elements (an object is looked at whole), or that frees what a
// collection found, takes as long as that, 0.3 to 1.3 ms.
static const size_t COLLECTOR_WORK = 10000;

vm::AsyncCounts Project::async_counts() {
	return program && program->valid_ ? vm::AsyncDebug(program->interpreter()).counts() : vm::AsyncCounts{};
}

void Project::dump_waiting_tasks() {
	if (!program || !program->valid_) { UtilityFunctions::print("ActionScript: no waiting tasks."); return; }
	const auto waits = vm::AsyncDebug(program->interpreter()).waits();
	if (waits.empty()) UtilityFunctions::print("ActionScript: no waiting tasks.");
	for (const std::string &line : waits) UtilityFunctions::print(String::utf8(line.c_str()));
}

void Project::collect_step() {
	poll_web_worker_debug();
	free_instances_freed_elsewhere();
	free_detached();
	if (program && program->valid_) {
		poll_worker_debugger();
		program->host().drain_signal_waits();
		program->interpreter().drain_workers();
		if (program->interpreter().has_scheduled_work()) program->interpreter().drain_tasks(Engine::get_singleton()->get_time_scale());
		program->interpreter().collect_step(COLLECTOR_WORK);
	}
#if !defined(KAS3_RUNTIME_ONLY)
	const bool ready = play::pending_reload() && program && program->valid_ && program->interpreter_ && !program->running() &&
			!program->interpreter_->has_jobs() && !program->interpreter_->heap().iterators.pending();
	const std::string library = play::poll(ready);
	if (!library.empty() && !source_debug_enabled()) program->install_native_edit(library);
#endif
}

void Project::watch() {
	static uint64_t looked = 0; // When, in milliseconds.
	const uint64_t time = Time::get_singleton()->get_ticks_msec();
	if (time - looked < WATCH_MILLIS) {
		return;
	}
	looked = time;
	if (program && program->valid_ && program->running()) {
		return; // A reload is made between the scripts' calls: this look is made again.
	}
	const uint64_t now = scripts_signature();
	// An editor writes a file in steps. A change is acted on once it has stayed the same for one look.
	if (now != watch_loaded && now == watch_seen) {
		watch_loaded = now;
		reload();
	}
	watch_seen = now;
	looks++;
}

// What reloads since the scene last started could not show on the objects alive: the classes left as they
// were. A restart that is asked for says what it does not make again of them.
static std::vector<std::string> left_since_start;

// What a scene started again would not make again, of the classes whose code that runs once changed: the
// Godot objects outside the scene that have their scripts, and objects of them that static fields reach.
static std::vector<std::string> kept_outside(const vm::Interpreter &p_running, const ir::Module &p_module,
		const std::vector<std::string> &p_classes) {
	std::vector<std::string> kept;
	const auto changed = [&](uint32_t p_class) {
		return std::find(p_classes.begin(), p_classes.end(), p_module.classes[p_class].name) != p_classes.end();
	};
	if (p_classes.empty()) {
		return kept;
	}
	SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
	for (const auto &[object, owner] : instances_outside(tree ? tree->get_current_scene() : nullptr)) {
		const godot::Node *node = Object::cast_to<godot::Node>(owner);
		if (changed(object->klass)) {
			kept.push_back(String(node && node->is_inside_tree() ? String(node->get_path()) : owner->to_string()).utf8().get_data());
		}
	}
	const std::vector<uint8_t> statics = vm::Reload::reached(p_running, {});
	for (uint32_t i = 0; i < statics.size(); i++) {
		if (statics[i] && changed(i)) {
			kept.push_back("objects of " + p_module.classes[i].name + " that static fields hold");
		}
	}
	return kept;
}

#if !defined(KAS3_RUNTIME_ONLY)
// Moves the running program onto a new build, the new program into `r_fresh`. A class of the library's
// containers that the new build no longer names, of which an object is alive, is added to the build. False,
// said, when an object alive has no place in the new program: the game carries on with the one it had.
static bool move_onto(vm::Interpreter &p_running, const ir::Module &p_old, GodotHost &p_host, const std::shared_ptr<ir::Module> &r_module,
		std::unique_ptr<vm::Interpreter> *r_fresh, Moved *r_moved, std::string &r_error) {
	const std::vector<std::string> statics = ir::static_changes(p_old, *r_module);
	const std::vector<std::string> run_once = ir::run_once_changes(p_old, *r_module);
	// Each try that fails for want of a container's class adds one of the old build's or more: it ends. (A
	// vector of vectors needs two: the inner one is met only once the outer one has its class.)
	for (;;) {
		auto fresh = new_interpreter(*r_module, p_host);
		fresh->set_worker_module({ r_module, {}, {}, source_debug_enabled() ? make_worker_debugger(*r_module) : nullptr });
		std::string missing;
		std::vector<uint8_t> lost;
		{
			vm::Reload moving(p_running, *fresh);
			const bool ready = instances_can_move(moving) && listeners_can_move(moving) && moving.tasks();
			if (ready) moving.globals();
			if (ready && moving.missing().empty()) {
				moving.cancel_jobs();
				moving.update_constants(statics);
				move_instances(p_running, moving);
				move_listeners(p_running, moving, Project::generation() + 1);
				moving.commit_task_waits();
				// With every object alive moved and the constants as the new code has them: the objects
				// whose constructors would give them other values now take those, where that can be done.
				r_moved->in_place = moving.update_in_place(run_once);
				for (const std::string &name : statics) {
					if (moving.statics_given(name)) {
						r_moved->statics.push_back(name);
					}
				}
				*r_fresh = std::move(fresh);
				return true;
			}
			if (!moving.worker_error().empty()) {
				r_error = moving.worker_error();
				UtilityFunctions::push_error(String("ActionScript: ") + String::utf8(moving.worker_error().c_str()));
				fresh->superseded();
				return false;
			}
			missing = moving.missing();
			lost = moving.missing_classes();
		}
		fresh->superseded(); // Godot's objects hold the running program's script objects, not this one's.
		fresh.reset();
		if (!vm::Reload::keep_containers(p_old, lost, r_module.get())) {
			UtilityFunctions::push_error(String("ActionScript: the scripts were not reloaded: an object of the class '") +
					String::utf8(missing.c_str()) + "' is alive, and the class is no longer there. Restart the game.");
			return false;
		}
	}
}

void Project::install_native_edit(const std::string &p_library) {
	// The source edit is already live. Use its exact module and never execute package initializers,
	// rerun a constructor or cancel a job to switch execution back to generated code.
	free_instances_freed_elsewhere();
	std::string why;
	auto compiled = NativeProgram::load(p_library, *module_, host_, time_limit(), remembers(), &why);
	if (compiled) {
		auto &target = compiled->interpreter();
		target.set_worker_module({ module_, compiled->worker_library() });
		vm::Reload moving(*interpreter_, target);
		if (instances_can_move(moving) && listeners_can_move(moving) && moving.tasks()) {
			moving.globals();
			if (moving.missing().empty()) {
				move_instances(*interpreter_, moving);
				move_listeners(*interpreter_, moving, generation() + 1);
				moving.commit_task_waits();
				interpreter_->superseded();
				native_ = std::move(compiled);
				loads_++;
			}
		}
		if (compiled) {
			why = !moving.worker_error().empty() ? moving.worker_error() : "could not move a live object " + moving.missing();
			target.superseded();
		}
	}
	if (!native_) {
		UtilityFunctions::push_warning(String("ActionScript: the edited scripts continue on the interpreter: ") + String::utf8(why.c_str()));
		return;
	}
	interpreter_.reset();
	host_.release_unused();
	UtilityFunctions::print("ActionScript: the edited scripts run as native code.");
}
#endif

void Project::reload() {
	reload_with_errors(nullptr);
}

bool Project::reload_with_errors(std::string *r_errors) {
#if defined(KAS3_RUNTIME_ONLY)
	if (r_errors) {
		*r_errors = "hot reload is unavailable in runtime-only builds";
	}
	return false;
#else
	if (program && program->valid_ && program->running()) {
		if (r_errors) {
			*r_errors = "cannot reload while a script is running";
		}
		return false;
	}
	if (program && program->valid_) {
		auto &vm = program->interpreter();
		if (vm.heap().iterators.pending()) {
			vm.heap().iterators.drain(vm); // Run cleanup with the source and captures that produced the abandoned iterator.
			if (vm.heap().iterators.pending()) {
				if (r_errors) *r_errors = "iterator cleanup scheduled more cleanup; retry after the next frame";
				return false;
			}
		}
	}
	if (!program || !program->valid_) {
		// Nothing is running: the scripts had errors. They are simply loaded again.
		unload();
		get();
		AS3Script::refresh_all();
		if (program->valid_) {
			UtilityFunctions::print("ActionScript: the scripts were loaded.");
			return true;
		}
		if (r_errors) {
			*r_errors = !program->load_error_.empty() ? program->load_error_ : std::string("scripts failed to load");
		}
		return false;
	}
	auto module = std::make_shared<ir::Module>();
	std::string errors;
	size_t count = 0;
	if (!compile_project(module.get(), &errors, &count)) {
		UtilityFunctions::push_error(String("ActionScript: the scripts have errors and were not reloaded. The game carries on with the ones it had.\n") +
				String::utf8(errors.c_str()));
		if (r_errors) {
			*r_errors = std::move(errors);
		}
		return false;
	}
	free_instances_freed_elsewhere(); // Before the instances are looked through: their objects are gone.
	Moved moved;
	std::unique_ptr<vm::Interpreter> fresh;
	// What has been running: the interpreter, or the one a program library's host keeps, whose objects are
	// laid out as the interpreter's and are moved as they are (vm/reload.h).
	const bool was_native = program->native_ != nullptr;
	if (!move_onto(program->interpreter(), *program->module_, program->host_, module, &fresh, &moved, errors)) {
		if (r_errors) {
			*r_errors = errors.empty() ? "an active class was removed; restart the game to apply this change" : std::move(errors);
		}
		return false;
	}
	loads_++;
	// The old program goes last: what it still holds (its static fields) is let go while it can be.
	std::unique_ptr<NativeProgram> native = std::move(program->native_);
	program->interpreter_.swap(fresh);
	program->module_.swap(module);
	publish_module(program->module_);
	// Godot's objects now hold the new program's script objects, not the old one's.
	(native ? native->interpreter() : *fresh).superseded();
	fresh.reset();
	native.reset();
	module.reset();
	// The program just let go of was the only other one that held what the host worked out for it.
	program->host_.release_unused();
#if defined(KAS3_TEST_COUNTS)
	if (std::getenv("KAS3_REPORT_PREPARED")) {
		const auto [kept, used] = program->host_.own_places();
		UtilityFunctions::print(String("ActionScript: ") + String::num_int64((int64_t)kept) + " calls keep a name of their own, " +
				String::num_int64((int64_t)used) + " of them the running program's");
	}
#endif
	AS3Script::refresh_all();
	String message = String("ActionScript: reloaded ") + String::num_int64((int64_t)count) + " scripts.";
	if (was_native) {
		message += NativeProgram::linked() ? " The interpreter runs the edits. Rebuild the app to run them as native code."
										   : " They ran as native code. The interpreter runs the edits.";
	}
	UtilityFunctions::print(message);
	say_moved(moved);
	if (play::builds() && !source_debug_enabled() && !NativeProgram::linked() && NativeProgram::path().empty()) {
		play::build_ahead(program->module_);
	} else {
		play::forget_reload();
	}
	for (const auto &[name, why] : moved.in_place.left) {
		if (std::find(left_since_start.begin(), left_since_start.end(), name) == left_since_start.end()) {
			left_since_start.push_back(name);
		}
	}
	// A reload starts no scene again for the code's sake. A scene whose own file was edited is another
	// matter: its file is all it is made from. And a scene that is being started again is made once more,
	// so that its objects have one build's code throughout.
	Restart restart;
	restart.scenes = refresh_scenes();
	kas3::restart_scene(restart);
	return true;
#endif
}

void Project::restart_scene() {
	free_instances_freed_elsewhere();
	Restart restart;
	restart.asked = true;
	restart.classes = std::move(left_since_start);
	left_since_start.clear();
	if (program && program->valid_) {
		restart.kept = kept_outside(program->interpreter(), *program->module_, restart.classes);
	}
	kas3::restart_scene(restart);
}

void Project::reload_now() {
#if !defined(KAS3_RUNTIME_ONLY)
	if (program && program->valid_ && program->running()) {
		UtilityFunctions::push_error("ActionScript: the scripts can't be reloaded while AS3 runs: the reload was not made.");
		return;
	}
	// Godot's debugger asks whenever the editor saves any script: nothing to do if no AS3 file changed.
	const uint64_t now = scripts_signature();
	if (program && program->valid_ && now == watch_loaded) {
		return;
	}
	watch_loaded = watch_seen = now; // What is read now: the watch need not reload it again.
	reload();
#endif
}

void Project::unload() {
	play::forget_reload();
	stop_watching();
	forget_restart();
	publish_module(nullptr);
	// First, so that whatever is destroyed along with the program (a listener held through one of its
	// static fields) knows the program is no longer there to be used.
	free_instances_freed_elsewhere();
	free_detached();
	if (program && program->valid_) {
		release_listeners(); // While the interpreter is still there to free what they hold.
		// And what the program holds, with loops among it: freeing a Godot object can call back into the
		// interpreter, which must still be there to be found.
		program->interpreter().clear_globals();
		program->interpreter().collect();
	}
	loads_++;
	delete program;
	program = nullptr;
	left_since_start.clear();
	forget_reached();
	forget_class_text();
	forget_class_signals();
	forget_folders();
}

uint32_t Project::class_of_file(const ir::Module &p_module, std::string_view p_path) {
	// The class named after the file and declared in it: two folders may each have a Thing.as.
	const size_t slash = p_path.find_last_of('/');
	const size_t start = slash == std::string_view::npos ? 0 : slash + 1;
	const size_t end = p_path.rfind('.');
	const std::string_view stem = p_path.substr(start, end == std::string_view::npos || end < start ? std::string_view::npos : end - start);
	for (size_t i = 0; i < p_module.classes.size(); i++) {
		const ir::Class &klass = p_module.classes[i];
		const size_t dot = klass.name.rfind('.');
		if ((dot == std::string::npos ? klass.name : klass.name.substr(dot + 1)) != stem || klass.constructor == ir::NONE) {
			continue;
		}
		const uint32_t file = p_module.functions[klass.constructor].file;
		if (file < p_module.files.size() && p_module.files[file] == p_path) {
			return (uint32_t)i;
		}
	}
	return ir::NONE;
}

uint32_t Project::class_of_file(std::string_view p_path) const {
	return class_of_file(*module_, p_path);
}

static std::thread::id main_thread;

void note_main_thread() {
	main_thread = std::this_thread::get_id();
}

bool on_main_thread() {
	return std::this_thread::get_id() == main_thread;
}

void refuse_thread(uint32_t p_function) {
	// Read the thread-safe module snapshot so a worker never triggers Project::get() or races with reload().
	const std::shared_ptr<const ir::Module> module = Project::module_snapshot();
	std::string name = module && p_function < module->functions.size() ? module->functions[p_function].name : std::string("a method");
	UtilityFunctions::push_error(String::utf8(("Error: " + name + "() was called by Godot from another thread. AS3 runs on the main thread only: the call was not made.").c_str()));
}

} // namespace kas3
