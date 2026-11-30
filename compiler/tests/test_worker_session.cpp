// The persistent AS3 handler must retain state after a failed message and keep the original throw site.
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "worker_session.h"
#include "worker_values.h"

using namespace kas3;

int main() {
	Compilation compilation;
	compilation.add("Sum.as",
			"package { public class Sum {\n"
			" private static const UNIT:int = 1; private static var mutable:int; private var total:int;\n"
			" public function onMessage(n:int):int {\n"
			"  if (n < 0) throw new Error(\"negative quantity\");\n"
			"  if (n == 17) return mutable; total += n * UNIT; return total;\n"
			" }\n} }\n");
	compilation.add("mainOnly.as", "package { public var mainOnly:int = failOnStartup(); } "
			"function failOnStartup():int { throw new Error(\"main only\"); }");
	compilation.check();
	CHECK_EQ(compilation.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(compilation, &module));
	if (check::failures()) return check::finish();
	vm::WorkerSession session(module, module.entry_class, 1000);
	vm::StandaloneOutput out;
	vm::Interpreter main(module, out);
	for (int i = 0; i < 3; ++i) {
		vm::Slot value;
		value.bits = 0;
		value.i = i == 1 ? -1 : 3;
		vm::WorkerBytes bytes;
		CHECK(vm::write_worker_value(module, ir::Kind::I32, value, bytes));
		vm::WorkerReply reply = session.execute(i + 1, bytes);
		CHECK_EQ(reply.id, static_cast<uint32_t>(i + 1));
		if (i == 1) {
			CHECK(reply.error.find("negative quantity") != std::string::npos);
			CHECK(reply.error.find("Sum/onMessage") != std::string::npos);
			CHECK(reply.error.find("Sum.as:4") != std::string::npos);
		} else {
			CHECK_EQ(reply.error, std::string());
			CHECK(vm::read_worker_value(main.heap(), ir::Kind::I32, reply.value, value));
			CHECK_EQ(value.i, i == 0 ? 3 : 6);
		}
	}
	vm::Slot denied;
	denied.bits = 17;
	vm::WorkerBytes data;
	CHECK(vm::write_worker_value(module, ir::Kind::I32, denied, data));
	CHECK(session.execute(4, data).error.find("mutable") != std::string::npos);
	return check::finish();
}
