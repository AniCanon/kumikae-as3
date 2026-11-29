// SharedArrayBuffers travel alongside the serialized AS3 graph on isolated browser origins.
#pragma once

#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
namespace kas3::vm {
struct WorkerBytes;
bool web_shared_atomics();
bool send_web_atomics(const WorkerBytes &p_bytes);
bool take_web_atomics(WorkerBytes &r_bytes);
}
#endif
