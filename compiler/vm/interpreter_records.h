// The records the interpreter keeps (vm/interpreter.h): its frames, where an error was thrown and what is
// kept of one on its way, a match and a property's key. Each is known in the class by the same name. Nothing but interpreter.h includes this.
#pragma once

#include "ir.h"
#include "runtime.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kas3 {
namespace vm {

// The request itself, on those registers: what the engine gave and the register it goes to (NONE for
// none), or false with an error raised if the engine refuses.
struct EngineAnswer {
	uint32_t target;
	ir::Kind kind;
	Slot result;
};

// A call in progress.
struct Frame {
	uint32_t function;
	uint32_t pc;
	size_t base; // Where its registers start in stack_.
	uint32_t result; // The caller's register for the value returned, or NONE.
	uint32_t arguments; // How many of its parameters the caller passed.
	// How many more than its parameters (ir::Function::takes_extra): untyped, in stack_ after its registers.
	uint32_t extras = 0;
	bool traced = false; // Its line is already in the trace of the error on its way out.
	// An object's own constructor, whose arguments are remembered: its return is told (vm/constructions.h).
	bool constructs = false;
	uint8_t bare_reads = 0; // Consecutive bare method reads in the frame's effect-free loop.
};

// Where an error was thrown, as the trace's first line says it.
struct Site {
	std::string function;
	std::string file;
	int32_t line = 0;
	uint32_t last_frame = ir::NONE; // Last physical frame visited while unwinding this trace.
};

// An error carried back from a call the engine made, kept until the instruction that made the call ends
// (Interpreter::carried_).
struct Carried {
	bool held = false;
	bool stopped = false; // It stops the run: Flash's #1502, which no catch stops.
	size_t frames = 0; // How many frames there were: the last is the one whose instruction it ends.
	Slot error{};
	std::string trace;
	size_t lines = 0;
	Site at;
};

// The trace of an error a `finally` caught, kept for when it is thrown again: by the depth of the frame
// and the register the finally keeps its error in, so that there is at most one for each finally.
struct Kept {
	size_t depth;
	uint32_t reg;
	std::string trace;
	size_t lines;
	Site site;
};

// A match: where it and each group start and end, by unit (-1 for a group that took no part).
struct Found {
	std::vector<int32_t> captures;
};

// A key as its holder keeps it: an element's index, a Dictionary's object, or text (always filled in but for
// an object).
struct PropertyKey {
	std::optional<uint32_t> index;
	Object *object = nullptr; // Held by the key it came from.
	Str *string = nullptr; // The original String key can be retained by a bound method.
	std::string owned_text;
	std::string_view borrowed; // The string slot is held until this property operation returns.
	std::string_view name() const { return borrowed.data() ? borrowed : std::string_view(owned_text); }
};

struct Prepared; // vm/engine_handles.h

// What the host worked out for one engine instruction when the program was loaded, and whether any of its
// operands is untyped (what refused_by_godot() has to look at as it runs).
struct EngineStep {
	const Prepared *prepared = nullptr;
	bool untyped = false;
};

} // namespace vm
} // namespace kas3
