#include "heap.h"

#include <cstdlib>

namespace kas3::vm {

namespace {
constexpr size_t MAX_FRAME_BYTES = 256 * 1024;
constexpr uint16_t MAX_FRAMES_PER_CLASS = 32;

size_t bytes_for(size_t p_slots) {
	return sizeof(Object) + p_slots * sizeof(Slot);
}
} // namespace

Heap::~Heap() {
	for (auto &bin : frame_bins_) {
		while (Object *block = bin.spare) {
			bin.spare = block->gc_next;
			std::free(block);
		}
	}
}

Object *Heap::allocate_object(uint32_t p_class) {
	const ir::Class &klass = module.classes[p_class];
	const size_t slots = object_slots(p_class);
	Object *list = list_for(p_class);
	Object *object = nullptr;
	if (!frame_bins_.empty() && frame_bins_[p_class].spare) {
		auto &bin = frame_bins_[p_class];
		object = bin.spare;
		bin.spare = object->gc_next;
		--bin.count;
		frame_bytes_ -= bytes_for(slots);
		reuse_object(object, p_class, list);
	} else {
		object = new_object(p_class, slots, list);
	}
	if (object) reset_fields(klass, object);
	return object;
}

bool Heap::keep_frame(Object *p_object) {
	if (frame_bins_.empty()) return false;
	auto &bin = frame_bins_[p_object->klass];
	if (!bin.eligible || bin.count >= MAX_FRAMES_PER_CLASS) return false;
	const size_t bytes = bytes_for(object_slots(p_object->klass));
	if (bytes > MAX_FRAME_BYTES - frame_bytes_) return false;
	retire_object(p_object);
	p_object->gc_next = bin.spare;
	bin.spare = p_object;
	++bin.count;
	frame_bytes_ += bytes;
	return true;
}

} // namespace kas3::vm
