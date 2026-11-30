// Connect a browser worker's asynchronous inspection port to the game's remote debugger.
#pragma once

namespace kas3 {
#if defined(KAS3_WEB_SOURCE_DEBUGGER) && defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
void begin_web_worker_debug();
void poll_web_worker_debug();
void end_web_worker_debug();
const char *web_worker_script();
#else
inline void poll_web_worker_debug() {}
#endif
} // namespace kas3

