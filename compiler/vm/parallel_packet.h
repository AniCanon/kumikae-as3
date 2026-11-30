// Fixed-width range messages travel between matching compiler runtimes.
#pragma once

#include "worker_transport.h"

#include <cstring>

namespace kas3::vm {

inline void range_data(WorkerBytes &p_bytes, const void *p_data, size_t p_size) {
	if (!p_size) return;
	const auto *first = static_cast<const uint8_t *>(p_data);
	p_bytes.insert(p_bytes.end(), first, first + p_size);
}

template <typename T> void range_word(WorkerBytes &p_bytes, T p_value) {
	range_data(p_bytes, &p_value, sizeof(p_value));
}

struct RangeReader {
	const WorkerBytes &bytes;
	size_t at = 0;
	const uint8_t *take(size_t p_size) {
		if (p_size > bytes.size() - at) return nullptr;
		const auto *first = bytes.data() + at;
		at += p_size;
		return first;
	}
	template <typename T> bool read(T &r_value) {
		const auto *data = take(sizeof(T));
		if (data) std::memcpy(&r_value, data, sizeof(T));
		return data != nullptr;
	}
	bool done() const { return at == bytes.size(); }
};

} // namespace kas3::vm
