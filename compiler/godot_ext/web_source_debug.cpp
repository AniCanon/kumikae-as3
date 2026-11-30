#if defined(KAS3_WEB_SOURCE_DEBUGGER) && defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#include "web_source_debug.h"
#include "web_worker.h"
#include "web_debug_bootstrap.gen.h"

#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace godot;

namespace kas3 {
namespace {
bool enabled = false;
bool capture = false;

EM_JS(int, browser_jspi, (), {
	return typeof WebAssembly.Suspending === 'function' && typeof WebAssembly.promising === 'function';
});

EM_JS(void, browser_command, (const char *encoded), {
	Module.kas3WorkerDebugger.command(JSON.parse(UTF8ToString(encoded)));
});

EM_JS(int, browser_event, (char *output, int capacity), {
	const queue = Module.kas3WorkerDebugger.outgoing;
	if (!queue.length) return 0;
	const encoded = queue[0] instanceof Uint8Array ? queue[0] : new TextEncoder().encode(JSON.stringify(queue[0]));
	if (encoded.length > capacity) { queue[0] = encoded; return encoded.length; }
	HEAPU8.set(encoded, output);
	queue.shift();
	return encoded.length;
});

EM_JS(void, browser_shutdown, (), { Module.kas3WorkerDebugger.shutdown(); });

bool receive(const String &p_kind, const Array &p_data) {
	if (p_data.size() != 1 || p_data[0].get_type() != Variant::DICTIONARY) return false;
	const Dictionary command = p_data[0];
	if (String(command.get("kind", "")) != p_kind) return false;
	browser_command(JSON::stringify(command).utf8().get_data());
	return true;
}
} // namespace

const char *web_worker_script() {
	if (!enabled) return WEB_WORKER.packed;
	return browser_jspi() ? WEB_DEBUG_JSPI.packed : WEB_DEBUG_ASYNCIFY.packed;
}

void begin_web_worker_debug() {
	enabled = OS::get_singleton()->is_debug_build() && FileAccess::file_exists(WEB_DEBUG_JSPI.packed);
	if (!enabled) return;
	auto *engine = EngineDebugger::get_singleton();
	capture = engine->is_active() && engine->has_capture("core");
	if (capture) engine->register_message_capture("kas3_web", callable_mp_static(&receive));
	browser_debug_start(capture);
}

void poll_web_worker_debug() {
	if (!capture) return;
	for (int i = 0; i < 64; ++i) {
		const int size = browser_event(nullptr, 0);
		if (!size) break;
		PackedByteArray bytes;
		if (bytes.resize(size) != OK) return;
		browser_event(reinterpret_cast<char *>(bytes.ptrw()), size);
		const Dictionary packet = JSON::parse_string(bytes.get_string_from_utf8());
		Array data;
		data.push_back(packet);
		EngineDebugger::get_singleton()->send_message(String("kas3_web:") + String(packet["kind"]), data);
	}
}

void end_web_worker_debug() {
	if (!enabled) return;
	if (capture) EngineDebugger::get_singleton()->unregister_message_capture("kas3_web");
	browser_shutdown();
	capture = enabled = false;
}
} // namespace kas3
#endif

