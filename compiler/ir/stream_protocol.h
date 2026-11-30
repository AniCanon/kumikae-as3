// Private fields of compiler-generated buffered streams. State in fields is traced, released and reloaded.
#pragma once

#include <cstdint>

namespace kas3::ir::stream_protocol {
enum Field : uint32_t { CURRENT, ACTIVE, QUEUE, HEAD, COUNT, LIMIT, INPUTS, SIGNAL, STARTED, ENDED, FAILED, ERROR, LEFT };
} // namespace kas3::ir::stream_protocol
