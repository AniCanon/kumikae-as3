// A message is a snapshot. Object IDs in a message preserve aliases and cycles without sharing AS3 references.
#pragma once

#include "heap.h"
#include "worker_transport.h"

namespace kas3 {
namespace vm {

bool write_worker_value(const ir::Module &p_module, ir::Kind p_kind, Slot p_value, WorkerBytes &r_bytes, EngineHandles *p_handles = nullptr, bool p_job_result = false);
bool read_worker_value(Heap &p_heap, ir::Kind p_kind, const WorkerBytes &p_bytes, Slot &r_owned, uint32_t p_class = ir::NONE, std::string_view p_engine = {});

bool take_job_result(Heap &p_heap, ir::Kind p_kind, WorkerReply &p_reply, Slot &r_value, uint32_t p_class, std::string_view p_engine);

bool write_job_arguments(const ir::Module &p_module, uint32_t p_function, const Slot *p_values, size_t p_count, WorkerBytes &r_bytes,
		EngineHandles *p_handles = nullptr, const std::vector<Vector *> &p_last_use = {}, const uint32_t *p_order = nullptr);
bool read_job_arguments(Heap &p_heap, const WorkerBytes &p_bytes, uint32_t &r_function, std::vector<Slot> &r_arguments);

} // namespace vm
} // namespace kas3
