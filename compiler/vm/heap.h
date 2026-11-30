// Who holds what, with no frame in sight: giving a value another holder, letting one go, and freeing an
// object whose last reference went with all it holds. The interpreter has one; whatever else runs a
// program over the same values (native code's host) reaches it, and the library works on it (vm/library.h).
// It also keeps what the library reads of the module and its host once and no frame owns: the host's clock,
// a class's methods by name, the engine's operators by name, and the one value of each static function.
#pragma once

#include "clock.h"
#include "collector.h"
#include "constructions.h"
#include "engine_handles.h"
#include "engine_source.h"
#include "fields.h"
#include "ir.h"
#include "iterator_finalizers.h"
#include "runtime.h"
#include "task_failures.h"

#include <memory>

#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kas3 {
namespace vm {

// An operator an engine instruction names, worked out once from its entry: AS3's spelling ("-" for the
// description's "unary-"), and whether it compares (== and !=, which take a missing value).
struct OperatorName {
	std::string_view spelling;
	bool compares = false;
	int number = -1; // Godot's number for it (Variant::Operator), the entry's second word.
};

class Heap {
public:
	const ir::Module &module;
	EngineHandles &handles;
	EngineSource &source;
	Clock &clock; // The host's time and zone, for Date.
	Collector collector; // After the module: it reads the classes.
	// Told of each object of a program's class that is freed, where what objects were constructed with is
	// remembered; null where it is not.
	Constructions *constructions = nullptr;
	IteratorFinalizers iterators;
	std::unique_ptr<TaskFailures> task_failures;
	TaskFailures &failure_records(Output &p_output);
	std::unordered_set<Object *> task_cancellations; // Weak until consumed or the frame is retired.
	// How many slots an object of a program's class is made with (runtime.h, new_object): its own
	// (fields.h), and where what it was constructed with is remembered, the room that is kept in. Every
	// object of such a class is made with this many, so that the room is there for each one.
	size_t object_slots(uint32_t p_class) {
		sized_ = true;
		return slots_of(module.classes[p_class]) + (constructions ? constructions->room(p_class) : 0);
	}
	// Whether an object has been made with object_slots(): from then on, what they say may not change.
	bool sized() const { return sized_; }

	uint32_t atomic_class = ir::NONE;
	Heap(const ir::Module &p_module, EngineHandles &p_handles, EngineSource &p_source, Clock &p_clock = SystemClock::instance());
	~Heap();
	// All fields have their AS3 defaults and the caller owns the first reference.
	Object *allocate_object(uint32_t p_class);
	Heap(const Heap &) = delete;
	Heap &operator=(const Heap &) = delete;

	// Gives up the reference a slot holds, and empties it.
	void drop(ir::Kind p_kind, Slot &p_slot);
	void copy_any(Slot &r_target, Slot p_value);
	void drop_any(Slot p_value); // Gives up what an untyped value holds.
	Slot share(ir::Kind p_kind, Slot p_value); // The value with a reference of its own.
	void put(ir::Kind p_kind, Slot &p_target, Slot p_owned); // Stores it, giving up what was there.
	void assign(ir::Kind p_kind, Slot &p_slot, void *p_value); // Takes over one reference.
	void release_object(Object *p_object);
	// Frees an object whose last reference is gone, and whatever that in turn leaves unreferenced.
	void drop_object(Object *p_object);
	// The list a new object of the class is made on (runtime.h, new_object): the collector's, or none.
	Object *list_for(uint32_t p_class) { return collector.list_for(p_class); }
	// The function a class runs for a method of that name, its own or inherited, or NONE: read once from
	// the module, for whatever looks a method up by its name as the program runs.
	uint32_t find_method(uint32_t p_class, std::string_view p_name) const;
	// An operator by its engine name, or (NONE: a program built without Godot's names) none Godot can
	// number; and all of them, by engine name.
	OperatorName operator_named(uint32_t p_name, std::string_view p_spelling) const {
		return p_name == ir::NONE ? OperatorName{ p_spelling, false, -1 } : operators_[p_name];
	}
	const std::vector<OperatorName> &operators() const { return operators_; }
	// The one function value of a static function, once made (vm/library.h, make_function): kept here with
	// a reference until whoever runs the program lets go of them all, before it goes.
	Object *&lone_function(uint32_t p_function);
	void release_lone_functions();

private:
	std::vector<std::unordered_map<std::string, uint32_t>> methods_; // Per class: a method's function by name.
	std::vector<OperatorName> operators_; // By engine name: what an operator's entry says, read once.
	std::vector<Object *> lone_functions_;
	std::vector<Object *> dying_; // Objects whose last reference is gone, still to be freed.
	// Each spare is empty and outside the collector. Reuse starts a new object of the same layout.
	struct FrameBin {
		Object *spare = nullptr;
		uint16_t count = 0;
		uint16_t limit = 0;
	};
	std::vector<FrameBin> frame_bins_; // Empty for a program with no async frames.
	size_t frame_bytes_ = 0;
	bool keep_frame(Object *p_object);
	bool sized_ = false;
	bool freeing_ = false; // drop_object() is freeing them: one called meanwhile adds to the list.
	void let_go(ir::Kind p_kind, Slot &p_slot); // One slot of an object being freed.
};

} // namespace vm
} // namespace kas3
