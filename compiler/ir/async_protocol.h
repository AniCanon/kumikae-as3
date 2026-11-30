// Fields shared by every Task, including the asynchronous frame which produces its result.
#pragma once

#include "ir_module.h"

#include <cstdint>
#include <string_view>

namespace kas3 {
namespace ir {
namespace async_protocol {

// Older packed programs used the global name. A script can now declare its own global Cancelled.
inline bool is_cancelled(const Class &p_class) {
	return p_class.built_in && (p_class.name == "kumikae.concurrent.Cancelled" || p_class.name == "Cancelled");
}

inline bool typed_task_name(std::string_view p_name) { return p_name.compare(0, 6, "Task.<") == 0; }
inline bool task_name(std::string_view p_name) { return p_name == "Task" || typed_task_name(p_name); }

// The plain Task reference erases its result type. The concrete protocol layouts retain their
// native result slots and therefore cannot physically inherit the plain Task's untyped result slot.
inline bool accepts_typed_task(std::string_view p_concrete, std::string_view p_target, std::string_view p_first_field) {
	return p_target == "Task" && p_first_field == "$status" && typed_task_name(p_concrete);
}

inline constexpr char DEBUG_GENERATOR[] = "$debug:generator"; // Hidden local holding the producer across async pulls.
inline constexpr char DEBUG_LOCAL[] = "$debug:"; // Debug-library frames expose named spills to a stopped debugger.
inline constexpr char OWNER_SLOT[] = "$ownerSlot"; // Dense owner and task indices, used only while registered.
constexpr uint32_t STATUS = 0;
constexpr uint32_t RESULT = 1;
constexpr uint32_t ERROR = 2;
constexpr uint32_t COMPLETION_ORDER = 3;
// A frame which awaits a signal adds its dense scheduler index immediately after its resume state.
constexpr uint32_t SIGNAL_INDEX = COMPLETION_ORDER + 2;
constexpr uint32_t RESUME = 0; // Virtual method on resumable frames.
enum Status : int32_t { PENDING, FULFILLED, FAILED };

} // namespace async_protocol
} // namespace ir
} // namespace kas3
