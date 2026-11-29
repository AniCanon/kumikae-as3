#include "worker_graph.h"

#include "held.h"
#include "library.h"
#include "worker_wire.h"

namespace kas3::vm {

struct WorkerGraphScan {
	struct Leaf {
		Counted *original;
		Counted *replacement = nullptr;
		uint32_t references = 0;
		bool string;
	};
	Heap &heap;
	bool plain;
	std::vector<Object *> objects;
	std::unordered_map<Object *, uint32_t> references;
	std::unordered_map<Counted *, Leaf> leaves;

	void edge(Object *p_object) {
		if (!p_object) return;
		auto [it, fresh] = references.emplace(p_object, 0);
		if (fresh) objects.push_back(p_object);
		++it->second;
	}

	static Counted *leaf(ir::Kind kind, Slot value, bool &r_string) {
		r_string = kind == ir::Kind::Str || (kind == ir::Kind::Any && any::tag(value) == AnyTag::String);
		if (kind == ir::Kind::Str) return static_cast<Str *>(value.p);
		if (r_string || (kind == ir::Kind::Any && any::tag(value) == AnyTag::Wide)) return static_cast<Counted *>(any::pointer(value));
		return nullptr;
	}

	bool visit(ir::Kind kind, Slot value) {
		if (ir::is_engine(kind)) return value.p == nullptr;
		if (kind == ir::Kind::Obj) edge(static_cast<Object *>(value.p));
		if (kind == ir::Kind::Any) {
			if (any::is_engine(value)) return false;
			if (any::tag(value) == AnyTag::Object) edge(static_cast<Object *>(any::pointer(value)));
		}
		bool string;
		if (Counted *held = leaf(kind, value, string)) {
			auto it = leaves.try_emplace(held, Leaf{ held, nullptr, 0, string }).first;
			++it->second.references;
		}
		return true;
	}

	bool complete(Object *p_root) {
		edge(p_root);
		for (size_t i = 0; i < objects.size(); ++i) {
			Object *object = objects[i];
			if (object->paired || object->klass >= heap.module.classes.size() || !worker_class(heap.module, object->klass)) return false;
			const auto &type = heap.module.classes[object->klass];
			if (!plain && type.element == ir::Kind::Void && !type.table) return false;
			bool safe = true;
			each_held(type, object, [&](ir::Kind kind, Slot &value) { if (safe) safe = visit(kind, value); });
			if (!safe) return false;
		}
		for (const auto &[obj, count] : references) if (obj->references != count) return false;
		return true;
	}

	bool prepare_leaves() {
		for (auto &[held, part] : leaves) {
			if (held->references == part.references) continue;
			if (held->references < part.references) return false;
			part.replacement = part.string ? static_cast<Counted *>(new_string(static_cast<Str *>(held)->view())) :
					static_cast<Counted *>(new_wide(static_cast<Wide *>(held)->value));
			if (!part.replacement) return false;
		}
		return true;
	}

	~WorkerGraphScan() {
		for (auto &[key, part] : leaves) {
			if (!part.replacement) continue;
			if (part.string) free_string(static_cast<Str *>(part.replacement));
			else free_wide(static_cast<Wide *>(part.replacement));
		}
	}

	void move_values(WorkerGraph &graph) {
		for (auto *object : objects) {
			const auto &type = heap.module.classes[object->klass];
			bool rekey = false;
			each_held(type, object, [&](ir::Kind kind, Slot &value) {
				bool string;
				auto *held = leaf(kind, value, string);
				if (!held) return;
				auto *replacement = leaves.find(held)->second.replacement;
				if (!replacement) return;
				if (kind == ir::Kind::Str) value.p = replacement;
				else value = string ? any::string(static_cast<Str *>(replacement)) : any::wide(static_cast<Wide *>(replacement));
				rekey |= string;
			});
			auto storage = WorkerGraph::Storage::Object;
			if (type.table) {
				storage = WorkerGraph::Storage::Table;
				if (rekey) entries_of(object)->rebuild_keys();
			} else if (type.element != ir::Kind::Void) {
				storage = WorkerGraph::Storage::Vector;
				auto *v = static_cast<Vector *>(object);
				if (rekey && v->properties) v->properties->rebuild_keys();
			}
			list_remove(object);
			object->gc_count = 0;
			object->gc_state = 0;
			graph.blocks_.push_back({ object, storage, slots_of(type) });
		}
		for (auto &[key, part] : leaves) {
			Counted *owned = part.original;
			if (part.replacement) {
				owned->references -= part.references;
				owned = part.replacement;
				owned->references = part.references;
				part.replacement = nullptr;
			}
			if (part.string) graph.strings_.push_back(static_cast<Str *>(owned));
			else graph.wide_.push_back(static_cast<Wide *>(owned));
		}
		leave_heap(graph.blocks_.size(), graph.strings_.size());
	}
};

std::unique_ptr<WorkerGraph> WorkerGraph::take(Heap &p_source, Object *p_root, bool p_plain_objects) {
	if (!p_root) return nullptr;
	WorkerGraphScan scan{ p_source, p_plain_objects && !p_source.constructions, {}, {}, {} };
	if (!scan.complete(p_root) || !scan.prepare_leaves()) return nullptr;
	auto graph = std::make_unique<WorkerGraph>();
	scan.move_values(*graph);
	return graph;
}

bool WorkerGraph::adopt(Heap &heap, uint32_t expected, Slot &out) {
	if (blocks_.empty()) return false;
	Object *root = blocks_.front().object;
	if (root->klass >= heap.module.classes.size()) return false;
	if (expected != ir::NONE && (expected >= heap.module.classes.size() || !is_class(heap.module, root, expected))) return false;
	for (const auto &part : blocks_) {
		if (part.object->klass >= heap.module.classes.size()) return false;
		if (part.storage == Storage::Object && heap.object_slots(part.object->klass) != part.slots) return false;
	}
	enter_heap(blocks_.size(), strings_.size());
	for (const auto &part : blocks_) {
		if (auto *list = heap.list_for(part.object->klass)) list_insert(list, part.object);
	}
	out.p = root;
	blocks_.clear();
	strings_.clear();
	wide_.clear();
	return true;
}

WorkerGraph::~WorkerGraph() {
	// All edges stay inside this pending packet. Freeing the raw blocks once also disposes of cycles.
	enter_heap(blocks_.size(), strings_.size());
	for (const auto &part : blocks_) {
		if (part.storage == Storage::Table) free_table(part.object);
		else if (part.storage == Storage::Vector) {
			auto *vector = static_cast<Vector *>(part.object);
			free_properties(vector);
			free_vector(vector);
		} else free_object(part.object);
	}
	for (auto *text : strings_) free_string(text);
	for (auto *number : wide_) free_wide(number);
}

} // namespace kas3::vm
