#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#include "web_atomic_cells.h"
#include "worker_transport.h"

#include <emscripten.h>

namespace kas3::vm {
namespace {

EM_JS(int, can_share, (), {
	return globalThis.crossOriginIsolated === true && typeof SharedArrayBuffer === 'function';
});

// A handle is local to this Wasm instance. Its C++ owner releases the map entry;
// structured clone and the JS message queue retain buffers that are still in transit.
EM_JS(uint32_t, register_cell, (int p_index, int32_t p_value), {
	try {
		const buffer = p_index < 0 ? new SharedArrayBuffer(4) : Module['kas3IncomingCells'][p_index];
		if (!(buffer instanceof SharedArrayBuffer) || buffer.byteLength !== 4) return 0;
		const slot = new Int32Array(buffer);
		if (p_index < 0) Atomics.store(slot, 0, p_value);
		const cells = Module['kas3AtomicCells'] || (Module['kas3AtomicCells'] = new Map());
		let handle = Module['kas3LastCell'] || 0;
		do { handle = handle % 2147483647 + 1; } while (cells.has(handle));
		Module['kas3LastCell'] = handle;
		cells.set(handle, slot);
		return handle;
	} catch (e) { return 0; }
});

EM_JS(void, release_cell, (uint32_t p_handle), { Module['kas3AtomicCells'].delete(p_handle); });
EM_JS(int32_t, load_cell, (uint32_t p_handle), { return Atomics.load(Module['kas3AtomicCells'].get(p_handle), 0); });
EM_JS(void, store_cell, (uint32_t p_handle, int32_t p_value), { Atomics.store(Module['kas3AtomicCells'].get(p_handle), 0, p_value); });
EM_JS(int32_t, add_cell, (uint32_t p_handle, int32_t p_value), { return Atomics.add(Module['kas3AtomicCells'].get(p_handle), 0, p_value); });
EM_JS(int32_t, exchange_cell, (uint32_t p_handle, int32_t p_expected, int32_t p_value), {
	return Atomics.compareExchange(Module['kas3AtomicCells'].get(p_handle), 0, p_expected, p_value);
});

EM_JS(void, append_outgoing, (uint32_t p_handle), {
	const out = Module['kas3OutgoingCells'] || (Module['kas3OutgoingCells'] = []);
	out.push(Module['kas3AtomicCells'].get(p_handle).buffer);
});
EM_JS(void, reset_outgoing, (), { Module['kas3OutgoingCells'] = undefined; });
EM_JS(uint32_t, incoming_count, (), { return Module['kas3IncomingCells']?.length || 0; });
EM_JS(void, reset_incoming, (), { Module['kas3IncomingCells'] = undefined; });

} // namespace

bool web_shared_atomics() { return can_share(); }

AtomicValue::~AtomicValue() {
	if (handle_) release_cell(handle_);
}

uint32_t AtomicValue::share() {
	if (!handle_) handle_ = register_cell(-1, local_.load());
	return handle_;
}

int32_t AtomicValue::load() const { return handle_ ? load_cell(handle_) : local_.load(); }
void AtomicValue::store(int32_t p_value) {
	if (handle_) store_cell(handle_, p_value);
	else local_.store(p_value);
}
int32_t AtomicValue::fetch_add(int32_t p_delta) { return handle_ ? add_cell(handle_, p_delta) : local_.fetch_add(p_delta); }
void AtomicValue::compare_exchange_strong(int32_t &r_expected, int32_t p_replacement) {
	if (handle_) r_expected = exchange_cell(handle_, r_expected, p_replacement);
	else local_.compare_exchange_strong(r_expected, p_replacement);
}

bool send_web_atomics(const WorkerBytes &p_bytes) {
	if (p_bytes.atomics.empty()) return true;
	if (!web_shared_atomics()) return false;
	for (const auto &cell : p_bytes.atomics) {
		const uint32_t handle = cell->share();
		if (!handle) {
			reset_outgoing();
			return false;
		}
		append_outgoing(handle);
	}
	return true;
}

bool take_web_atomics(WorkerBytes &r_bytes) {
	r_bytes.atomics.clear();
	const auto count = incoming_count();
	for (uint32_t i = 0; i < count; ++i) {
		const uint32_t handle = register_cell(i, 0);
		if (!handle) {
			r_bytes.atomics.clear();
			reset_incoming();
			return false;
		}
		r_bytes.atomics.push_back(std::make_shared<AtomicValue>(0, handle));
	}
	reset_incoming();
	return true;
}

} // namespace kas3::vm
#endif
