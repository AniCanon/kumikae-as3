// The two VMs run the same module and target. Numeric vector storage can move in a single bulk copy.
#pragma once

#include "worker_values.h"

namespace kas3 {
namespace vm {

constexpr uint32_t NEW_WORKER_OBJECT = 1u << 31;
constexpr unsigned MAX_WORKER_DEPTH = 256;

inline bool worker_class(const ir::Class &p_class) {
	return !p_class.built_in && !p_class.table && !p_class.array && !p_class.is_interface &&
			p_class.native_base.empty() && p_class.name != "kumikae.concurrent.Worker" &&
			p_class.element_bare == ir::Bare::None;
}

inline bool worker_scalar(ir::Kind p_kind) {
	return p_kind != ir::Kind::Void && !ir::is_held(p_kind);
}

inline size_t worker_scalar_size(ir::Kind p_kind) {
	if (p_kind == ir::Kind::U8 || p_kind == ir::Kind::Bool) return 1;
	if (p_kind == ir::Kind::I32 || p_kind == ir::Kind::U32) return 4;
	return 8; // Scalar F32 slots hold the rounded value as a double.
}

} // namespace vm
} // namespace kas3
