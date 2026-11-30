// The AS3 interpreter joins the game debugger that Godot already owns.
#pragma once

#include "worker_code.h"

namespace kas3 {
namespace vm { class Interpreter; }

bool source_debug_enabled();
std::shared_ptr<vm::WorkerDebugger> make_worker_debugger(const ir::Module &p_module);
void poll_worker_debugger(bool p_frame = false);
void attach_source_debugger(vm::Interpreter &p_vm);

} // namespace kas3
