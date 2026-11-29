// Multiple copied arguments form one snapshot, so aliases between parameter positions are preserved.
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "worker_session.h"
#include "worker_values.h"

using namespace kas3;

int main() {
	Compilation compilation;
	compilation.add("Jobs.as", "package { public class Jobs {\n"
			" public static function sum(a:Jobs, b:Jobs):int { if (a != b) throw new Error(\"lost alias\"); return a.value + b.value; }\n"
			" public var value:int; } }");
	compilation.check();
	ir::Module module;
	CHECK(ir::lower(compilation, &module));
	if (check::failures()) return check::finish();
	uint32_t job = ir::NONE;
	for (uint32_t i = 0; i < module.functions.size(); ++i) if (module.functions[i].name == "Jobs/sum") job = i;
	CHECK(job < module.functions.size());
	vm::StandaloneOutput output;
	vm::Interpreter owner(module, output);
	vm::Slot args[2], value;
	args[0].p = args[1].p = owner.construct(module.entry_class);
	value.bits = 9;
	owner.set_field(static_cast<vm::Object *>(args[0].p), 0, value);
	vm::WorkerBytes bytes;
	CHECK(vm::write_job_arguments(module, job, args, 2, bytes));
	value.i = 10;
	owner.set_field(static_cast<vm::Object *>(args[0].p), 0, value);
	vm::WorkerSession worker(module, ir::NONE, 1000);
	vm::WorkerReply reply = worker.execute(7, bytes);
	CHECK_EQ(reply.id, 7u);
	CHECK_EQ(reply.error, std::string());
	CHECK(vm::read_worker_value(owner.heap(), ir::Kind::I32, reply.value, value));
	CHECK_EQ(value.i, 18);
	owner.release_object(static_cast<vm::Object *>(args[0].p));
	return check::finish();
}
