// Snapshot the entire message before a successful post returns to AS3.
#include "worker_wire.h"

#include <cstring>

namespace kas3 {
namespace vm {
namespace {

struct Writer {
	const ir::Module &module;
	WorkerBytes &bytes;
	std::unordered_map<const Object *, uint32_t> ids;

	void raw(const void *p_data, size_t p_size) {
		if (p_size) {
			const auto *data = static_cast<const uint8_t *>(p_data);
			bytes.insert(bytes.end(), data, data + p_size);
		}
	}
	void word(uint32_t p_word) { raw(&p_word, sizeof(p_word)); }

	bool value(ir::Kind p_kind, Slot p_value, unsigned p_depth) {
		if (worker_scalar(p_kind)) {
			raw(&p_value, worker_scalar_size(p_kind));
			return true;
		}
		if (p_kind == ir::Kind::Str) {
			const auto *string = static_cast<Str *>(p_value.p);
			word(string ? string->size() : ir::NONE);
			if (string) raw(string->data(), string->size());
			return true;
		}
		if (p_kind != ir::Kind::Obj) return false;
		auto *object = static_cast<Object *>(p_value.p);
		if (!object) {
			word(0);
			return true;
		}
		auto [where, fresh] = ids.emplace(object, static_cast<uint32_t>(ids.size() + 1));
		if (!fresh) {
			word(where->second);
			return true;
		}
		if (object->klass >= module.classes.size() || p_depth >= MAX_WORKER_DEPTH) return false;
		const ir::Class &type = module.classes[object->klass];
		if (type.name == ATOMIC_CLASS) {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
			return false; // An independent Wasm instance cannot access this atomic memory.
#else
			if (!atomic_cell(object)) return false;
			word(NEW_WORKER_OBJECT | where->second);
			word(object->klass);
			word(static_cast<uint32_t>(bytes.atomics.size()));
			bytes.atomics.push_back(*atomic_cell(object));
			return true;
#endif
		}
		if (!worker_class(type)) return false;
		word(NEW_WORKER_OBJECT | where->second);
		word(object->klass);
		if (type.element != ir::Kind::Void) {
			const auto *vector = static_cast<const Vector *>(object);
			word(vector->length);
			word(vector->fixed);
			if (worker_scalar(type.element) && type.element != ir::Kind::Bool) {
				raw(vector->places, vector->length * place_size(vector));
				return true;
			}
			if (type.element != ir::Kind::Bool && !ir::is_reference(type.element)) return false;
			for (uint32_t i = 0; i < vector->length; ++i) {
				if (!value(type.element, place(vector, i), p_depth + 1)) return false;
			}
			return true;
		}
		for (uint32_t i = 0; i < type.fields.size(); ++i) {
			if (!value(type.fields[i].kind, field(type, object, i), p_depth + 1)) return false;
		}
		return true;
	}
};

} // namespace

bool write_worker_value(const ir::Module &p_module, ir::Kind p_kind, Slot p_value, WorkerBytes &r_bytes) {
	r_bytes.clear();
	r_bytes.atomics.clear();
	Writer writer{ p_module, r_bytes, {} };
	return writer.value(p_kind, p_value, 0);
}

bool write_job_arguments(const ir::Module &p_module, uint32_t p_function, const Slot *p_values, size_t p_count, WorkerBytes &r_bytes) {
	if (p_function >= p_module.functions.size()) return false;
	const auto &job = p_module.functions[p_function];
	if (!job.is_static || job.rest || p_count < job.required || p_count > job.parameters) return false;
	r_bytes.clear();
	r_bytes.atomics.clear();
	Writer writer{ p_module, r_bytes, {} };
	writer.word(p_function);
	writer.word(static_cast<uint32_t>(p_count));
	for (size_t i = 0; i < p_count; ++i) {
		if (!writer.value(job.registers[i], p_values[i], 0)) return false;
	}
	return true;
}

} // namespace vm
} // namespace kas3
