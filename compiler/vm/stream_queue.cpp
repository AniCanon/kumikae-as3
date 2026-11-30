#include "stream_buffers.h"

#include "interpreter.h"
#include "stream_protocol.h"

namespace kas3::vm {

using namespace ir::stream_protocol;

bool StreamBuffers::enqueue(Object *p_stream, Slot p_value) {
	auto &count = own_field(p_stream, COUNT).u;
	auto &head = own_field(p_stream, HEAD).u;
	const uint32_t limit = own_field(p_stream, LIMIT).u;
	auto *queue = static_cast<Vector *>(own_field(p_stream, QUEUE).p);
	if (limit && count == limit) {
		if (!write_element(vm_.library_, queue, head, p_value)) return false;
		head = (head + 1) % queue->length;
		return true;
	}
	if (!queue || count == queue->length) {
		const uint32_t type = vm_.module().classes[p_stream->klass].fields[QUEUE].klass;
		if (count == MAX_VECTOR_LENGTH) {
			vm_.out_of_memory();
			return false;
		}
		const uint32_t maximum = limit ? std::min(limit, MAX_VECTOR_LENGTH) : MAX_VECTOR_LENGTH;
		const uint32_t capacity = std::min(maximum, std::max(4u, count * 2));
		Vector *grown = vector_new(vm_.library_, type, capacity, false);
		if (!grown) return false;
		for (uint32_t i = 0; i < count; ++i) {
			const size_t from = (static_cast<size_t>(head) + i) % queue->length;
			const Slot empty = place(grown, i);
			set_place(grown, i, place(queue, from));
			set_place(queue, from, empty);
		}
		head = 0;
		Slot owned{};
		owned.p = queue = grown;
		vm_.set_field(p_stream, QUEUE, owned);
	}
	const size_t end = (static_cast<size_t>(head) + count) % queue->length;
	if (!write_element(vm_.library_, queue, end, p_value)) return false;
	++count;
	return true;
}

bool StreamBuffers::dequeue(Object *p_stream) {
	auto *queue = static_cast<Vector *>(own_field(p_stream, QUEUE).p);
	auto &head = own_field(p_stream, HEAD).u;
	auto &count = own_field(p_stream, COUNT).u;
	const auto &type = vm_.module().classes[queue->klass];
	const Slot old = place(queue, head);
	Slot value{};
	if (!read_element(vm_.library_, type, old, &value)) return false;
	if (!queue->bare) vm_.discard(type.element, old);
	set_place(queue, head, {});
	head = (head + 1) % queue->length;
	--count;
	vm_.set_field(p_stream, CURRENT, value);
	return true;
}

} // namespace kas3::vm
