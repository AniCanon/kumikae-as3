// Source debugger for an independent Wasm WorkerSession. The release worker uses neither this hook nor its JS port.
#pragma once

#include "worker_code.h"

namespace kas3::vm {
std::shared_ptr<WorkerDebugger> make_web_worker_debugger();
void copy_web_worker_frames(Interpreter &p_vm);
}
