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
	bool job_inputs = false;
	size_t next_input = 0;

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

	bool any_value(Slot &r_owned, unsigned p_depth) {
		uint32_t label;
		if (!word(label)) return false;
		if (label == WORKER_ARRAY_HOLE) { r_owned = any::hole(); return true; }
		if (label > static_cast<uint32_t>(AnyTag::Wide)) return false;
		const auto tag = static_cast<AnyTag>(label);
		Slot payload{};
		switch (tag) {
			case AnyTag::Undefined: r_owned = any::undefined(); return true;
			case AnyTag::Null: r_owned = any::null(); return true;
			case AnyTag::Int: case AnyTag::Boolean:
				if (!word(payload.u) || (tag == AnyTag::Boolean && payload.u > 1)) return false;
				r_owned = tag == AnyTag::Boolean ? any::boolean(payload.u != 0) : any::integer(static_cast<int32_t>(payload.u));
				return true;
			case AnyTag::Number:
				if (!raw(&payload.d, sizeof(double))) return false;
				r_owned = any::number(payload.d);
				return true;
			case AnyTag::Wide: {
				if (!raw(&payload.l, sizeof(int64_t))) return false;
				auto *wide = new_wide(payload.l);
				if (!wide) return false;
				r_owned = any::wide(wide);
				return true;
			}
			case AnyTag::Value: case AnyTag::Godot:
				if (!value(tag == AnyTag::Value ? ir::Kind::Val : ir::Kind::Ref, payload, ir::NONE, p_depth) || !payload.p) return false;
				r_owned = tag == AnyTag::Value ? any::godot_value(payload.p) : any::godot_object(payload.p);
				return true;
			case AnyTag::String: case AnyTag::Object:
				if (!value(tag == AnyTag::String ? ir::Kind::Str : ir::Kind::Obj, payload, ir::NONE, p_depth) || !payload.p) return false;
				r_owned = tag == AnyTag::String ? any::string(static_cast<Str *>(payload.p)) : any::object(static_cast<Object *>(payload.p));
				return true;
			default: return false;
		}
	}

	bool properties(Entries *p_entries, uint32_t p_count, unsigned p_depth) {
		if (!p_entries || p_count > (bytes.size() - cursor) / (3 * sizeof(uint32_t))) return false;
		for (uint32_t i = 0; i < p_count; ++i) {
			uint32_t hidden;
			Slot key{}, v{};
			if (!word(hidden) || hidden > 1 || !any_value(key, p_depth)) return false;
			if (any::tag(key) != AnyTag::String || p_entries->find_text(static_cast<Str *>(any::pointer(key))->view()) || !any_value(v, p_depth)) {
				heap.drop(ir::Kind::Any, key);
				return false;
			}
			p_entries->add(key, v, hidden != 0);
		}
		return true;
	}

	bool value(ir::Kind p_kind, Slot &r_owned, uint32_t p_class, unsigned p_depth, std::string_view p_engine = {}) {
		if (p_kind == ir::Kind::Any) return any_value(r_owned, p_depth);
		if (worker_scalar(p_kind)) {
			r_owned.bits = 0;
			return raw(&r_owned, worker_scalar_size(p_kind)) && (p_kind != ir::Kind::Bool || r_owned.bits <= 1);
		}
		uint32_t tag;
		if (!word(tag)) return false;
		if (job_inputs && p_kind == ir::Kind::Ref) return false;
		if (ir::is_engine(p_kind)) {
			if (!tag) return true;
			if (tag == ir::NONE && p_kind == ir::Kind::Ref) {
				uint32_t index;
				if (!word(index) || index >= bytes.resources.size()) return false;
				r_owned.p = heap.handles.receive_worker_resource(bytes.resources[index]);
				if (!r_owned.p) return false;
			} else {
				if (tag > bytes.size() - cursor ||
						!heap.handles.unpack_worker_value(p_kind, bytes.data() + cursor, tag, r_owned.p)) return false;
				cursor += tag;
			}
			if (!p_engine.empty() && !heap.handles.is_class(r_owned.p, p_engine)) {
				heap.handles.drop(r_owned.p);
				r_owned.p = nullptr;
				return false;
			}
			return true;
		}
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
		if (!worker_class(heap.module, p_class)) return nullptr;
		if (type.table) {
			uint32_t count;
			if (!word(count)) return nullptr;
			auto *table = new_table(p_class, heap.list_for(p_class));
			if (!table) return nullptr;
			objects.push_back(table);
			return properties(entries_of(table), count, p_depth + 1) ? table : nullptr;
		}
		if (type.element != ir::Kind::Void) return read_vector(type, p_class, p_depth);
		Object *object = new_object(p_class, heap.object_slots(p_class), heap.list_for(p_class));
		if (!object) return nullptr;
		objects.push_back(object);
		for (uint32_t i = 0; i < type.fields.size(); ++i) {
			const ir::Field &f = type.fields[i];
			if (!value(f.kind, field(type, object, i), f.klass, p_depth + 1, f.engine_type)) return nullptr;
		}
		return object;
	}

	Vector *read_vector(const ir::Class &p_type, uint32_t p_class, unsigned p_depth) {
		uint32_t length, fixed;
		if (!word(length) || !word(fixed) || fixed > 1 || length > MAX_VECTOR_LENGTH) return nullptr;
		const bool packed = p_type.element_bare != ir::Bare::None || (worker_scalar(p_type.element) && p_type.element != ir::Kind::Bool);
		if (!packed && p_type.element != ir::Kind::Bool && p_type.element != ir::Kind::Any &&
				!ir::is_reference(p_type.element) && !ir::is_engine(p_type.element)) return nullptr;
		size_t width = packed ? place_size(p_type.element == ir::Kind::U8, narrow_places(p_type)) :
				p_type.element == ir::Kind::Bool ? 1 : sizeof(uint32_t);
		if (length > (bytes.size() - cursor) / width) return nullptr;
		auto *vector = new_vector_of(p_type, p_class, length, fixed != 0, heap.list_for(p_class));
		if (!vector) return nullptr;
		objects.push_back(vector);
		if (job_inputs && bytes.inputs && next_input < bytes.inputs->size() && (*bytes.inputs)[next_input].id() == objects.size()) {
			return length == 0 && worker_scalar(p_type.element) && (*bytes.inputs)[next_input++].adopt(vector) ? vector : nullptr;
		}
		if (packed) return raw(vector->places, length * width) ? vector : nullptr;
		for (uint32_t i = 0; i < length; ++i) {
			if (!value(p_type.element, slots_of(vector)[i], p_type.element_check, p_depth + 1, p_type.element_type)) return nullptr;
		}
		if (p_type.array) {
			uint32_t count;
			if (!word(count) || (count && !properties(properties_of(vector), count, p_depth + 1))) return nullptr;
		}
		return vector;
	}
};

} // namespace

bool read_worker_value(Heap &p_heap, ir::Kind p_kind, const WorkerBytes &p_bytes, Slot &r_owned, uint32_t p_class, std::string_view p_engine) {
	Reader reader{ p_heap, p_bytes, 0, {} };
	r_owned.bits = 0;
	if (reader.value(p_kind, r_owned, p_class, 0, p_engine) && reader.cursor == p_bytes.size()) return true;
	p_heap.drop(p_kind, r_owned);
	return false;
}

bool take_job_result(Heap &heap, ir::Kind kind, WorkerReply &reply, Slot &value, uint32_t klass, std::string_view engine) {
	if (reply.value.scalar.kind != ir::Kind::Void) {
		if (!worker_scalar(kind) || reply.value.scalar.kind != kind || (kind == ir::Kind::Bool && reply.value.scalar.value.bits > 1)) return false;
		value = reply.value.scalar.value;
		return true;
	}
	if (reply.owned) return kind == ir::Kind::Obj && reply.owned->adopt(heap, klass, value);
	return reply.value.empty() ? kind == ir::Kind::Any : read_worker_value(heap, kind, reply.value, value, klass, engine);
}

bool read_job_arguments(Heap &p_heap, const WorkerBytes &p_bytes, uint32_t &r_function, std::vector<Slot> &r_arguments) {
	if (p_bytes.scalar.job != ir::NONE) {
		if (!valid_job_scalar(p_heap.module, p_bytes.scalar)) return false;
		r_function = p_bytes.scalar.job;
		r_arguments.clear();
		if (p_bytes.scalar.kind != ir::Kind::Void) r_arguments.push_back(p_bytes.scalar.value);
		return true;
	}
	Reader reader{ p_heap, p_bytes, 0, {}, true };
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
		std::string_view engine = initialized < job.engine_types.size() ? job.engine_types[initialized] : std::string_view();
		if (!reader.value(job.registers[initialized], argument, klass, 0, engine)) break;
	}
	if (initialized == count && reader.cursor == p_bytes.size()) return true;
	for (size_t i = 0; i < initialized; ++i) p_heap.drop(job.registers[i], r_arguments[i]);
	r_arguments.clear();
	return false;
}

} // namespace vm
} // namespace kas3
