// The AS3 interpreter joins the game debugger that Godot already owns.
#pragma once

namespace kas3 {
namespace vm { class Interpreter; }

bool source_debug_enabled();
void attach_source_debugger(vm::Interpreter &p_vm);

} // namespace kas3
