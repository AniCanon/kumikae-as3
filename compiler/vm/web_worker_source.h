// A Web host supplies the standalone interpreter script when the first worker opens.
#pragma once

#include <cstdint>
#include <vector>

namespace kas3::vm {

using WebWorkerSource = std::vector<uint8_t> (*)();
void set_web_worker_source(WebWorkerSource p_source);

} // namespace kas3::vm
