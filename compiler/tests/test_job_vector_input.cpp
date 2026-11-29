// A single-use input packet can take numeric places only after validating all job arguments.
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "worker_values.h"

using namespace kas3;

int main() {
	Compilation source;
	source.add("Job.as", "package { public class Job { public static function size(v:Vector.<Number>, extra:Array):uint { return v.length; } } }");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	if (check::failures()) return check::finish();
	uint32_t fn = ir::NONE;
	for (uint32_t i = 0; i < module.functions.size(); ++i) if (module.functions[i].name == "Job/size") fn = i;
	CHECK(fn < module.functions.size());
	if (check::failures()) return check::finish();
	const uint32_t klass = module.functions[fn].parameter_classes[0];
	vm::StandaloneOutput output;
	vm::Interpreter sender(module, output), worker(module, output);
	auto *vector = vm::new_vector_of(module.classes[klass], klass, 8192, true, nullptr);
	vm::Slot args[2]{};
	args[0].p = vector;
	vm::slots_of(vector)[17].d = 12.5;
	void *places = vector->places;
	vm::WorkerBytes wire;
	CHECK(vm::write_job_arguments(module, fn, args, 2, wire));
	CHECK(wire.size() > 8192 * sizeof(double));
	CHECK(vector->places == places);
	auto *array = vm::new_vector_of(module.classes[module.array_class], module.array_class, 1, false, nullptr);
	vm::slots_of(array)[0] = vm::any::godot_object(vector); // Job inputs reject this tag without querying or retaining an engine handle.
	args[1].p = array;
	CHECK(!vm::write_job_arguments(module, fn, args, 2, wire, nullptr, vector));
	CHECK(vector->places == places && vector->length == 8192);
	args[1].p = nullptr;
	vm::slots_of(array)[0] = vm::any::undefined();
	sender.release_object(array);
	CHECK(vm::write_job_arguments(module, fn, args, 2, wire, nullptr, vector));
	CHECK(wire.size() < 100 && vector->places == nullptr && vector->length == 0);
	uint32_t job;
	std::vector<vm::Slot> received;
	CHECK(vm::read_job_arguments(worker.heap(), wire, job, received));
	if (received.size() == 2) {
		auto *moved = static_cast<vm::Vector *>(received[0].p);
		CHECK(moved != vector && moved->places == places && moved->length == 8192 && moved->fixed);
		CHECK(vm::slots_of(moved)[17].d == 12.5);
		worker.release_object(moved);
	}
	CHECK(!vm::read_job_arguments(worker.heap(), wire, job, received)); // A second receiver cannot acquire it.
	sender.release_object(vector);
	return check::finish();
}
