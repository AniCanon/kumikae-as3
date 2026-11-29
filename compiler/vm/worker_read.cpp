// Recreate only receiving-heap values. Temporary roots keep back references alive on every failure path.
#include "worker_wire.h"

#include "library.h"

#include <cstring>

namespace kas3 {
namespace vm {
namespace {

struct Reader {
	Heap &heap;
	const WorkerBytes &bytes;
	size_t cursor = 0;
	std::vector<Object *> objects;

	~Reader() {
		for (Object *object : objects) heap.release_object(object);
	}
	bool raw(void *p_to, size_t p_size) {
		if (p_size > bytes.size() - cursor) return false;
		if (p_size) std::memcpy(p_to, bytes.data() + cursor, p_size);
		cursor += p_size;
		return true;
	}
	bool word(uint32_t &r_word) { return raw(&r_word, sizeof(r_word)); }

	bool value(ir::Kind p_kind, Slot &r_owned, uint32_t p_class, unsigned p_depth) {
		if (worker_scalar(p_kind)) {
			r_owned.bits = 0;
			return raw(&r_owned, worker_scalar_size(p_kind)) && (p_kind != ir::Kind::Bool || r_owned.bits <= 1);
		}
		uint32_t tag;
		if (!word(tag)) return false;
		if (p_kind == ir::Kind::Str) {
			if (tag == ir::NONE) return true;
			if (tag > bytes.size() - cursor) return false;
			r_owned.p = new_string({ reinterpret_cast<const char *>(bytes.data() + cursor), tag });
			cursor += tag;
			return r_owned.p;
		}
		if (p_kind != ir::Kind::Obj) return false;
		if (!tag) return true;
		Object *object;
		if ((tag & NEW_WORKER_OBJECT) == 0) {
			if (tag > objects.size()) return false;
			object = objects[tag - 1];
		} else {
			uint32_t klass;
			if ((tag ^ NEW_WORKER_OBJECT) != objects.size() + 1 || !word(klass) || klass >= heap.module.classes.size() ||
					p_depth >= MAX_WORKER_DEPTH) return false;
			object = read_object(klass, p_depth);
			if (!object) return false;
		}
		if (p_class != ir::NONE && (p_class >= heap.module.classes.size() || !is_class(heap.module, object, p_class))) return false;
		retain(object);
		r_owned.p = object;
		return true;
	}

	Object *read_object(uint32_t p_class, unsigned p_depth) {
		const ir::Class &type = heap.module.classes[p_class];
		if (p_class == heap.atomic_class) {
			uint32_t index;
			if (!word(index) || index >= bytes.atomics.size()) return nullptr;
			Object *object = new_atomic(p_class, bytes.atomics[index]);
			if (object) objects.push_back(object);
			return object;
		}
		if (!worker_class(type)) return nullptr;
		if (type.element != ir::Kind::Void) return read_vector(type, p_class, p_depth);
		Object *object = new_object(p_class, heap.object_slots(p_class), heap.list_for(p_class));
		if (!object) return nullptr;
		objects.push_back(object);
		for (uint32_t i = 0; i < type.fields.size(); ++i) {
			const ir::Field &f = type.fields[i];
			if (!value(f.kind, field(type, object, i), f.klass, p_depth + 1)) return nullptr;
		}
		return object;
	}

	Vector *read_vector(const ir::Class &p_type, uint32_t p_class, unsigned p_depth) {
		uint32_t length, fixed;
		if (!word(length) || !word(fixed) || fixed > 1 || length > MAX_VECTOR_LENGTH) return nullptr;
		bool scalar = worker_scalar(p_type.element) && p_type.element != ir::Kind::Bool;
		if (!scalar && p_type.element != ir::Kind::Bool && !ir::is_reference(p_type.element)) return nullptr;
		size_t width = scalar ? place_size(p_type.element == ir::Kind::U8, narrow_places(p_type)) :
				p_type.element == ir::Kind::Bool ? 1 : sizeof(uint32_t);
		if (length > (bytes.size() - cursor) / width) return nullptr;
		auto *vector = new_vector_of(p_type, p_class, length, fixed != 0, heap.list_for(p_class));
		if (!vector) return nullptr;
		objects.push_back(vector);
		if (scalar) return raw(vector->places, length * width) ? vector : nullptr;
		for (uint32_t i = 0; i < length; ++i) {
			if (!value(p_type.element, slots_of(vector)[i], p_type.element_check, p_depth + 1)) return nullptr;
		}
		return vector;
	}
};

} // namespace

bool read_worker_value(Heap &p_heap, ir::Kind p_kind, const WorkerBytes &p_bytes, Slot &r_owned, uint32_t p_class) {
	Reader reader{ p_heap, p_bytes, 0, {} };
	r_owned.bits = 0;
	if (reader.value(p_kind, r_owned, p_class, 0) && reader.cursor == p_bytes.size()) return true;
	p_heap.drop(p_kind, r_owned);
	return false;
}

bool read_job_arguments(Heap &p_heap, const WorkerBytes &p_bytes, uint32_t &r_function, std::vector<Slot> &r_arguments) {
	Reader reader{ p_heap, p_bytes, 0, {} };
	uint32_t count;
	if (!reader.word(r_function) || r_function >= p_heap.module.functions.size() || !reader.word(count)) return false;
	const auto &job = p_heap.module.functions[r_function];
	if (!job.is_static || job.rest || count < job.required || count > job.parameters) return false;
	r_arguments.resize(count);
	size_t initialized = 0;
	for (; initialized < count; ++initialized) {
		auto &argument = r_arguments[initialized];
		argument.bits = 0;
		uint32_t klass = initialized < job.parameter_classes.size() ? job.parameter_classes[initialized] : ir::NONE;
		if (!reader.value(job.registers[initialized], argument, klass, 0)) break;
	}
	if (initialized == count && reader.cursor == p_bytes.size()) return true;
	for (size_t i = 0; i < initialized; ++i) p_heap.drop(job.registers[i], r_arguments[i]);
	r_arguments.clear();
	return false;
}

} // namespace vm
} // namespace kas3
