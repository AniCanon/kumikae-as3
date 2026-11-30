// Fields shared by every Task, including the asynchronous frame which produces its result.
#pragma once

#include <cstdint>

namespace kas3 {
namespace ir {
namespace async_protocol {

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
