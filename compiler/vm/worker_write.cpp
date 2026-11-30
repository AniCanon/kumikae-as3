// Snapshot the entire message before a successful post returns to AS3.
#include "worker_wire.h"

#include <algorithm>
#include <cstring>

namespace kas3 {
namespace vm {
namespace {

// Each Godot handle owns a reference. Count only edges in the outgoing AS3 graph before
// retaining the first engine object. External references make the result ineligible.
struct Resources {
	struct Entry { void *handle; uint32_t uses; };
	std::unordered_map<const void *, uint32_t> ids;
	std::vector<Entry> entries;

	bool enter(EngineHandles &p_host, void *p_handle, uint32_t &r_index) {
		const void *identity = p_host.worker_resource_identity(p_handle);
		if (!identity || entries.size() >= UINT32_MAX) return false;
		auto [at, fresh] = ids.emplace(identity, static_cast<uint32_t>(entries.size()));
		r_index = at->second;
		if (fresh) entries.push_back({ p_handle, 0 });
		if (entries[r_index].uses == UINT32_MAX) return false;
		++entries[r_index].uses;
		return true;
	}
	bool finish(EngineHandles &p_host, WorkerBytes &r_bytes) {
		for (const auto &entry : entries) {
			auto kept = p_host.worker_resource(entry.handle, entry.uses);
			if (!kept) return false;
			r_bytes.resources.push_back(std::move(kept));
		}
		return true;
	}
};

struct Writer {
	const ir::Module &module;
	WorkerBytes &bytes;
	EngineHandles *handles;
	std::unordered_map<const Object *, uint32_t> ids;
	enum class Use { Message, JobInput, JobResult };
	Use use = Use::Message;
	std::unique_ptr<Resources> resources = nullptr;
	const std::vector<Vector *> *last_use = nullptr;
	std::vector<std::pair<Vector *, uint32_t>> moved{};

	void raw(const void *p_data, size_t p_size) {
		if (p_size) {
			const auto *data = static_cast<const uint8_t *>(p_data);
			bytes.insert(bytes.end(), data, data + p_size);
		}
	}
	void word(uint32_t p_word) { raw(&p_word, sizeof(p_word)); }

	bool any_value(Slot p_value, unsigned p_depth) {
		if (any::is_hole(p_value)) { word(WORKER_ARRAY_HOLE); return true; }
		const auto tag = any::tag(p_value);
		word(static_cast<uint32_t>(tag));
		Slot payload{};
		switch (tag) {
			case AnyTag::Undefined: case AnyTag::Null: return true;
			case AnyTag::Int: word(static_cast<uint32_t>(any::to_int_payload(p_value))); return true;
			case AnyTag::Boolean: word(any::to_bool_payload(p_value)); return true;
			case AnyTag::Number:
				payload.d = any::to_number_payload(p_value);
				raw(&payload.d, sizeof(double));
				return true;
			case AnyTag::Wide:
				payload.l = static_cast<Wide *>(any::pointer(p_value))->value;
				raw(&payload.l, sizeof(int64_t));
				return true;
			case AnyTag::Value: case AnyTag::Godot:
				payload.p = any::pointer(p_value);
				return value(tag == AnyTag::Value ? ir::Kind::Val : ir::Kind::Ref, payload, p_depth);
			case AnyTag::String: case AnyTag::Object:
				payload.p = any::pointer(p_value);
				return value(tag == AnyTag::String ? ir::Kind::Str : ir::Kind::Obj, payload, p_depth);
			default: return false;
		}
	}

	bool properties(const Entries *p_entries, unsigned p_depth) {
		word(p_entries ? p_entries->size() : 0);
		if (!p_entries) return true;
		for (const Entry &entry : p_entries->all()) {
			if (any::tag(entry.key) == AnyTag::Undefined) continue;
			if (any::tag(entry.key) != AnyTag::String) return false;
			word(entry.hidden);
			if (!any_value(entry.key, p_depth) || !any_value(entry.value, p_depth)) return false;
		}
		return true;
	}

	bool value(ir::Kind p_kind, Slot p_value, unsigned p_depth) {
		if (p_kind == ir::Kind::Any) return any_value(p_value, p_depth);
		if (use == Use::JobInput && p_kind == ir::Kind::Ref) return false;
		if (ir::is_engine(p_kind)) {
			if (use == Use::JobResult && p_kind == ir::Kind::Ref && p_value.p) {
				if (!resources) resources = std::make_unique<Resources>();
				uint32_t index;
				if (!handles || !resources->enter(*handles, p_value.p, index)) return false;
				word(ir::NONE);
				word(index);
				return true;
			}
			const size_t start = bytes.size();
			word(0);
			if (!p_value.p) return true;
			if (!handles || !handles->pack_worker_value(p_kind, p_value.p, bytes)) return false;
			const size_t length = bytes.size() - start - sizeof(uint32_t);
			if (!length || length > UINT32_MAX) return false;
			const auto size = static_cast<uint32_t>(length);
			std::memcpy(bytes.data() + start, &size, sizeof(size));
			return true;
		}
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
			if (!atomic_cell(object)) return false;
			word(NEW_WORKER_OBJECT | where->second);
			word(object->klass);
			word(static_cast<uint32_t>(bytes.atomics.size()));
			bytes.atomics.push_back(*atomic_cell(object));
			return true;
		}
		if (!worker_class(module, object->klass)) return false;
		word(NEW_WORKER_OBJECT | where->second);
		word(object->klass);
		if (type.table) return properties(entries_of(object), p_depth + 1);
		if (type.element != ir::Kind::Void) {
			const auto *vector = static_cast<const Vector *>(object);
			if (last_use && vector->places && !vector->inline_places && type.element_bare == ir::Bare::None && worker_scalar(type.element)) {
				const auto candidate = std::find(last_use->begin(), last_use->end(), vector);
				if (candidate != last_use->end()) {
					moved.emplace_back(*candidate, where->second);
					word(0); // The packet carries the original places separately.
					word(vector->fixed);
					return true;
				}
			}
			word(vector->length);
			word(vector->fixed);
			if (type.element_bare != ir::Bare::None || (worker_scalar(type.element) && type.element != ir::Kind::Bool)) {
				raw(vector->places, vector->length * place_size(vector));
				return true;
			}
			if (type.element != ir::Kind::Bool && type.element != ir::Kind::Any && !ir::is_reference(type.element) && !ir::is_engine(type.element)) return false;
			for (uint32_t i = 0; i < vector->length; ++i) {
				if (!value(type.element, place(vector, i), p_depth + 1)) return false;
			}
			return !type.array || properties(vector->properties, p_depth + 1);
		}
		for (uint32_t i = 0; i < type.fields.size(); ++i) {
			if (!value(type.fields[i].kind, field(type, object, i), p_depth + 1)) return false;
		}
		return true;
	}
};

} // namespace

bool write_worker_value(const ir::Module &p_module, ir::Kind p_kind, Slot p_value, WorkerBytes &r_bytes, EngineHandles *p_handles, bool p_job_result) {
	r_bytes.clear();
	r_bytes.scalar = {};
	r_bytes.atomics.clear();
	r_bytes.inputs.reset();
	r_bytes.resources.clear();
	Writer writer{ p_module, r_bytes, p_handles, {}, p_job_result ? Writer::Use::JobResult : Writer::Use::Message };
	return writer.value(p_kind, p_value, 0) && (!writer.resources || writer.resources->finish(*p_handles, r_bytes));
}

bool write_job_arguments(const ir::Module &p_module, uint32_t p_function, const Slot *p_values, size_t p_count, WorkerBytes &r_bytes, EngineHandles *p_handles, const std::vector<Vector *> &p_last_use, const uint32_t *p_order) {
	if (p_function >= p_module.functions.size()) return false;
	const auto &job = p_module.functions[p_function];
	if (!job.is_static || job.rest || p_count < job.required || p_count > job.parameters || p_count > job.registers.size()) return false;
	r_bytes.clear();
	r_bytes.atomics.clear();
	r_bytes.resources.clear();
	r_bytes.inputs.reset();
	r_bytes.scalar = {};
	if (r_bytes.result != WorkerBytes::Result::Copy && p_count <= 1 && (!p_count || worker_scalar(job.registers[0]))) {
		r_bytes.scalar.job = p_function;
		if (p_count) {
			r_bytes.scalar.kind = job.registers[0];
			r_bytes.scalar.value.bits = 0;
			std::memcpy(&r_bytes.scalar.value, &p_values[p_order ? p_order[0] : 0], worker_scalar_size(job.registers[0]));
		}
		return true;
	}
	r_bytes.reserve(2 * sizeof(uint32_t) + p_count * sizeof(Slot));
	Writer writer{ p_module, r_bytes, p_handles, {}, Writer::Use::JobInput };
	writer.last_use = p_last_use.empty() ? nullptr : &p_last_use;
	writer.word(p_function);
	writer.word(static_cast<uint32_t>(p_count));
	for (size_t i = 0; i < p_count; ++i) {
		if (!writer.value(job.registers[i], p_values[p_order ? p_order[i] : i], 0)) return false;
	}
	if (!writer.moved.empty()) {
		r_bytes.inputs = std::make_unique<std::vector<JobVector>>();
		r_bytes.inputs->reserve(writer.moved.size());
		for (const auto &[vector, id] : writer.moved) r_bytes.inputs->emplace_back(vector, id);
	}
	return true;
}

} // namespace vm
} // namespace kas3
