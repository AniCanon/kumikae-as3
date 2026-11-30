// Play builds the project's program library by itself: when a game is run from its folder, the scripts as
// they are now are written as C++ (backend_cpp), built by the system's C++ compiler into a library under
// the project's `.godot/kas3`, and loaded. The compiler runs beside the game, never in its way: a run that
// finds no library for its scripts starts on the interpreter. Accepted edits can return to native code
// (godot_ext/play_cache.h says what is kept where; godot_ext/README.md, when this is done and when not).
#pragma once

#include "ir.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>

namespace kas3 {
namespace play {

// The headers generated code is built against, carried by the extension (tools/embed_runtime.py), so that
// a library is always built for the layout of the runtime that loads it, wherever the extension is
// installed; and one word for those headers and the backend together.
struct RuntimeHeader {
	const char *name;
	const char *text;
};
extern const RuntimeHeader RUNTIME_HEADERS[];
extern const size_t RUNTIME_HEADER_COUNT;
extern const char *const BUILD_IDENTITY;

// Write the program and its matching runtime headers. An empty result means success.
std::string write_sources(const ir::Module &p_module, const std::filesystem::path &p_folder, bool p_remember);

// The library Play built for these scripts, by its path, if it is there. Empty otherwise, and then, where
// Play builds (below), a build of it has been started and said, or why there is none has been said: once.
std::string library_for(const ir::Module &p_module);
// Request the native library for an accepted edit. A newer edit supersedes the pending result.
void build_ahead(std::shared_ptr<const ir::Module> p_module);
// Cheap frame check before inspecting jobs and iterator cleanup.
bool pending_reload();
// Advance background builds. When the caller can install native code, return the newest edited
// program's complete library once. A busy caller leaves the result available for a later frame.
std::string poll(bool p_ready = true);
// The project has ended. No later game can consume its pending edit.
void forget_reload();
// The game is ending: what is being written is waited for and its build started, so that a game closed at
// once still leaves the next run its library. The compiler itself is not waited for.
void finish();
// Whether Play builds here at all: the switch is on, a game is running (not the editor) from a project's
// folder, on a system whose shell and compiler this knows how to run.
bool builds();

} // namespace play
} // namespace kas3
