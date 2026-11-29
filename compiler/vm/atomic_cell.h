// Only the atomic integer is shared. Each interpreter owns its wrapper and one reference to the cell.
#pragma once

#include "fields.h"

#include <atomic>
#include <memory>

namespace kas3 {
namespace vm {

using AtomicCell = std::shared_ptr<std::atomic<int32_t>>;
inline constexpr std::string_view ATOMIC_CLASS = "kumikae.concurrent.AtomicInt";

inline AtomicCell *atomic_cell(Object *p_object) {
	return static_cast<AtomicCell *>(own_field(p_object, 0).p);
}
inline Object *new_atomic(uint32_t p_class, AtomicCell p_cell) {
	Object *object = new_object(p_class, 1, nullptr);
	if (object) own_field(object, 0).p = new AtomicCell(std::move(p_cell));
	return object;
}

} // namespace vm
} // namespace kas3
