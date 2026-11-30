#include "parallel_range.h"
#include "parallel_packet.h"

#include <algorithm>

namespace kas3::vm {

ParallelSnapshot::ParallelSnapshot(Heap &p_heap, const ParallelCapture &p_capture, uint32_t p_count, const ir::Function &p_body) : heap_(p_heap) {
	// A shared lexical frame also contains fields used only by neighboring closures. Fetches in
	// this body bound its read set, including $outer links to enclosing environments.
	std::unordered_set<uint32_t> fields;
	for (const auto &in : p_body.code) if (in.op == ir::Op::GetField) fields.insert(in.c);
	bind(p_capture, p_count, fields);
}
ParallelSnapshot::~ParallelSnapshot() {
	for (const auto &view : views_) heap_.release_object(view.owner);
}
void ParallelSnapshot::bind(const ParallelCapture &p_capture, uint32_t p_count, const std::unordered_set<uint32_t> &p_fields) {
	const auto klass = p_capture.atomic ? ir::NONE : p_capture.klass;
	range_word(bindings_, klass);
	if (klass == ir::NONE) {
		range_word(bindings_, p_capture.scalar.bits);
	} else if (auto *vector = p_capture.vector) {
		auto it = std::find_if(views_.begin(), views_.end(), [&](const auto &view) { return view.owner == vector; });
		range_word(bindings_, static_cast<uint32_t>(it - views_.begin()));
		if (it != views_.end()) return;
		const auto width = place_size(vector);
		const auto size = std::min(vector->length, p_count) * width;
		View view{ vector, vector->length, width, {}, {} };
		if (size) {
			auto *bytes = static_cast<const uint8_t *>(vector->places);
			view.original.assign(bytes, bytes + size);
		}
		retain(vector);
		views_.push_back(std::move(view));
	} else {
		for (uint32_t i = 0; i < p_capture.fields.size(); ++i) {
			if (p_fields.count(i)) bind(p_capture.fields[i], p_count, p_fields);
			else { range_word(bindings_, ir::NONE); range_word(bindings_, uint64_t{0}); }
		}
	}
}

WorkerBytes ParallelSnapshot::packet(uint32_t p_function, uint32_t p_begin, uint32_t p_count) const {
	WorkerBytes bytes;
	for (auto word : { ir::NONE, p_function, p_begin, p_count, static_cast<uint32_t>(views_.size()) }) range_word(bytes, word);
	for (const auto &view : views_) {
		const auto count = std::min(p_count, view.length - std::min(p_begin, view.length));
		range_word(bytes, view.owner->klass);
		range_word(bytes, count);
		if (count) range_data(bytes, view.original.data() + p_begin * view.width, count * view.width);
	}
	range_data(bytes, bindings_.data(), bindings_.size());
	return bytes;
}

bool ParallelSnapshot::accept(const WorkerBytes &p_data, uint32_t p_begin, uint32_t p_count) {
	RangeReader input{ p_data };
	for (auto &view : views_) {
		uint8_t changed;
		if (!input.read(changed) || changed > 1) return false;
		if (!changed) continue;
		const auto size = std::min(p_count, view.length - std::min(p_begin, view.length)) * view.width;
		const auto *bytes = input.take(size);
		if (!size || !bytes) return false;
		if (view.updated.empty()) view.updated = view.original;
		std::memcpy(view.updated.data() + p_begin * view.width, bytes, size);
	}
	return input.done();
}

bool ParallelSnapshot::commit() {
	// Validate every destination before publishing a single element. Input-only vectors and untouched
	// elements can be edited by the owner while the task is pending.
	for (bool publish : { false, true }) {
		for (const auto &view : views_) {
			if (view.updated.empty()) continue;
			if (view.owner->length != view.length) return false;
			auto *now = static_cast<uint8_t *>(view.owner->places);
			for (size_t i = 0; i < view.updated.size(); i += view.width) {
				const auto *before = view.original.data() + i;
				const auto *after = view.updated.data() + i;
				if (!std::memcmp(after, before, view.width)) continue;
				if (publish) std::memcpy(now + i, after, view.width);
				else if (std::memcmp(now + i, before, view.width)) return false;
			}
		}
	}
	return true;
}

} // namespace kas3::vm
