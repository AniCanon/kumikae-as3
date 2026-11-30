// Only the atomic integer is shared. Each interpreter owns its wrapper and one reference to the cell.
#pragma once

#include "fields.h"

#include <atomic>
#include <memory>

namespace kas3 {
namespace vm {

#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
// A local cell uses Wasm storage until a message first needs a shared browser buffer.
class AtomicValue {
	std::atomic<int32_t> local_;
	uint32_t handle_ = 0;

public:
	explicit AtomicValue(int32_t p_value, uint32_t p_handle = 0) : local_(p_value), handle_(p_handle) {}
	~AtomicValue();
	uint32_t share();
	int32_t load() const;
	void store(int32_t p_value);
	int32_t fetch_add(int32_t p_delta);
	void compare_exchange_strong(int32_t &r_expected, int32_t p_replacement);
};
#else
using AtomicValue = std::atomic<int32_t>;
#endif
using AtomicCell = std::shared_ptr<AtomicValue>;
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
