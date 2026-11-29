#include "parallel_capture.h"

namespace kas3 {
namespace vm {
namespace {

bool environment(const ir::Class &p_type) {
	return !p_type.fields.empty() && p_type.fields[0].name == "$outer";
}

} // namespace

ParallelCapture capture_environment(const ir::Module &p_module, Object *p_object) {
	ParallelCapture snapshot;
	if (!p_object) return snapshot;
	const auto &type = p_module.classes[p_object->klass];
	if (type.name == ATOMIC_CLASS && atomic_cell(p_object)) {
		snapshot.klass = p_object->klass;
		snapshot.atomic = *atomic_cell(p_object);
	} else if (type.element != ir::Kind::Void && !ir::is_held(type.element)) {
		const auto *vector = static_cast<const Vector *>(p_object);
		snapshot.klass = p_object->klass;
		snapshot.places = vector->places;
		snapshot.length = vector->length;
	} else if (environment(type)) {
		snapshot.klass = p_object->klass;
		snapshot.fields.resize(type.fields.size());
		for (uint32_t i = 0; i < type.fields.size(); ++i) {
			const auto &f = type.fields[i];
			const auto value = field(type, p_object, i);
			if (f.kind == ir::Kind::Obj && f.name != "$this") {
				snapshot.fields[i] = capture_environment(p_module, static_cast<Object *>(value.p));
			} else if (!ir::is_held(f.kind)) {
				snapshot.fields[i].scalar = value;
			}
		}
	}
	return snapshot;
}

Object *restore_environment(Heap &p_heap, const ParallelCapture &p_capture) {
	if (p_capture.klass == ir::NONE) return nullptr;
	const auto &type = p_heap.module.classes[p_capture.klass];
	if (p_capture.atomic) return new_atomic(p_capture.klass, p_capture.atomic);
	if (type.element != ir::Kind::Void) {
		auto *view = new_vector_of(type, p_capture.klass, 0, true, nullptr);
		if (view) {
			view->places = p_capture.places;
			view->length = view->capacity = p_capture.length;
			view->inline_places = true; // The view cannot resize or free the caller's storage.
		}
		return view;
	}
	auto *object = new_object(p_capture.klass, p_heap.object_slots(p_capture.klass), p_heap.list_for(p_capture.klass));
	if (!object) return nullptr;
	for (uint32_t i = 0; i < p_capture.fields.size(); ++i) {
		auto &slot = field(type, object, i);
		if (type.fields[i].kind == ir::Kind::Obj) {
			slot.p = restore_environment(p_heap, p_capture.fields[i]);
			if (p_capture.fields[i].klass != ir::NONE && !slot.p) {
				p_heap.release_object(object);
				return nullptr;
			}
		} else if (!ir::is_held(type.fields[i].kind)) {
			slot = p_capture.fields[i].scalar;
		}
	}
	return object;
}

} // namespace vm
} // namespace kas3
