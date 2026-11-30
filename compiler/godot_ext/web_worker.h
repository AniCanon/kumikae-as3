#pragma once

namespace kas3 {

inline constexpr const char *WEB_DEBUG_LIBRARY = "res://bin/web/libkas3_godot_debug.wasm";
struct WebWorkerScript { const char *kit; const char *packed; };
inline constexpr WebWorkerScript WEB_WORKER{ "res://bin/web/kas3_worker.js", "res://.kas3/worker.js" };
inline constexpr WebWorkerScript WEB_DEBUG_JSPI{ "res://bin/web/kas3_worker_debug_jspi.js", "res://.kas3/worker_debug_jspi.js" };
inline constexpr WebWorkerScript WEB_DEBUG_ASYNCIFY{ "res://bin/web/kas3_worker_debug_asyncify.js", "res://.kas3/worker_debug_asyncify.js" };

} // namespace kas3
