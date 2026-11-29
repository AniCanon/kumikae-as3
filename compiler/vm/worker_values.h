// A message is a snapshot. Object IDs in a message preserve aliases and cycles without sharing AS3 references.
#pragma once

#include "heap.h"
#include "worker_transport.h"

namespace kas3 {
namespace vm {

bool write_worker_value(const ir::Module &p_module, ir::Kind p_kind, Slot p_value, WorkerBytes &r_bytes);
bool read_worker_value(Heap &p_heap, ir::Kind p_kind, const WorkerBytes &p_bytes, Slot &r_owned, uint32_t p_class = ir::NONE);

} // namespace vm
} // namespace kas3
