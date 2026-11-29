// Fields shared by every Task, including the asynchronous frame which produces its result.
#pragma once

#include <cstdint>

namespace kas3 {
namespace ir {
namespace async_protocol {

constexpr uint32_t STATUS = 0;
constexpr uint32_t RESULT = 1;
constexpr uint32_t ERROR = 2;
constexpr uint32_t COMPLETION_ORDER = 3;
constexpr uint32_t RESUME = 0; // Virtual method on resumable frames.
enum Status : int32_t { PENDING, FULFILLED, FAILED };

} // namespace async_protocol
} // namespace ir
} // namespace kas3
