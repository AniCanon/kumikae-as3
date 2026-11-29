// The two VMs run the same module and target. Numeric vector storage can move in a single bulk copy.
#pragma once

#include "worker_values.h"
#include "worker_engine.h"
#include "any.h"
#include "table.h"

namespace kas3 {
namespace vm {

constexpr uint32_t NEW_WORKER_OBJECT = 1u << 31;
constexpr unsigned MAX_WORKER_DEPTH = 256;

constexpr uint32_t WORKER_ARRAY_HOLE = 0xff;

inline bool worker_class(const ir::Module &p_module, uint32_t p_index) {
	const auto &p_class = p_module.classes[p_index];
	if (p_index == p_module.array_class || p_index == p_module.object_class) return true;
	// A dynamically typed message may contain a compiler-generated frame or another native handle.
	const auto &name = p_class.name;
	if (name == "Task" || name.find("Task.<") == 0 || name.find("Sequence.<") == 0 || name.find("Stream.<") == 0 ||
			name.find("$task:") == 0 || name.find("$sequence:") == 0 || name.find("$stream:") == 0 || name.find("$buffered:") == 0) return false;
	return !p_class.built_in && !p_class.table && !p_class.array && !p_class.is_interface &&
			p_class.native_base.empty() && p_class.name != "kumikae.concurrent.Worker" &&
			(p_class.element_bare == ir::Bare::None ||
			(p_class.element_bare == ir::Bare::Vector2 && supports_worker_type("Vector2")));
}

inline bool worker_scalar(ir::Kind p_kind) {
	return p_kind != ir::Kind::Void && !ir::is_held(p_kind);
}

inline bool valid_job_scalar(const ir::Module &p_module, const WorkerBytes::Scalar &p_scalar) {
	if (p_scalar.job >= p_module.functions.size()) return false;
	const auto &fn = p_module.functions[p_scalar.job];
	if (!fn.is_static || fn.rest) return false;
	if (p_scalar.kind == ir::Kind::Void) return fn.required == 0;
	return fn.required <= 1 && fn.parameters && !fn.registers.empty() && worker_scalar(p_scalar.kind) &&
			fn.registers[0] == p_scalar.kind && (p_scalar.kind != ir::Kind::Bool || p_scalar.value.bits <= 1);
}

inline size_t worker_scalar_size(ir::Kind p_kind) {
	if (p_kind == ir::Kind::U8 || p_kind == ir::Kind::Bool) return 1;
	if (p_kind == ir::Kind::I32 || p_kind == ir::Kind::U32) return 4;
	return 8; // Scalar F32 slots hold the rounded value as a double.
}

} // namespace vm
} // namespace kas3
