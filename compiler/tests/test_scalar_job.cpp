// Compact native scalar replies and the independent-memory wire must agree on every scalar bit.
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "worker_session.h"
#include "worker_values.h"

#include <cstring>
using namespace kas3;

int main() {
	Compilation source;
	source.add("Jobs.as", R"(package { public class Jobs {
		public static function echo(a:Int64):Int64 { return a; }
		public static function flag(a:Boolean):Boolean { return a; }
		public static function narrow(a:byte):byte { return a; }
		public static function whole(a:uint):uint { return a; }
		public static function rounded(a:float):float { return a; }
		public static function number(a:Number):Number { return a; }
		public static function both(a:int,b:int=2):int { return a+b; }
		public static function nothing():void {}
	} })");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	if (check::failures()) return check::finish();
	vm::StandaloneOutput output;
	vm::Interpreter owner(module, output);
	vm::WorkerSession worker(module, ir::NONE, 5000);
	for (uint32_t fn = 0; fn < module.functions.size(); ++fn) {
		const auto &job = module.functions[fn];
		if (job.name.compare(0, 5, "Jobs/") != 0 || !job.is_static || job.name.find('$') != std::string::npos) continue;
		vm::Slot args[2];
		args[0].bits = 40;
		if (job.result == ir::Kind::I64) args[0].bits = 0x7fedcba987654321ull;
		if (ir::is_floating(job.result)) args[0].d = -2.75;
		if (job.result == ir::Kind::Bool) args[0].bits = 1;
		if (job.result == ir::Kind::U32) args[0].bits = 0xfedcba98u;
		args[1].bits = 2;
		const uint32_t count = job.required;
		vm::WorkerBytes bytes;
		CHECK(vm::write_job_arguments(module, fn, args, count, bytes));
		size_t width = 4;
		if (job.result == ir::Kind::I64 || ir::is_floating(job.result)) width = 8;
		if (job.result == ir::Kind::Bool || job.result == ir::Kind::U8) width = 1;
		CHECK_EQ(bytes.size(), static_cast<size_t>(8 + count * width));
		uint32_t header[2];
		std::memcpy(header, bytes.data(), 8);
		CHECK(header[0] == fn && header[1] == count);
		auto wire = worker.execute(5, bytes);
		CHECK(wire.error.empty());
		bytes.result = vm::WorkerBytes::Result::Plain;
		CHECK(vm::write_job_arguments(module, fn, args, count, bytes));
		CHECK(bytes.empty() && bytes.scalar.job == fn);
		uint32_t target = ir::NONE;
		std::vector<vm::Slot> unpacked;
		CHECK(vm::read_job_arguments(owner.heap(), bytes, target, unpacked));
		CHECK(target == fn && unpacked.size() == count && (!count || unpacked[0].bits == args[0].bits));
		auto local = worker.execute(6, bytes);
		CHECK(local.error.empty() && local.value.empty());
		if (job.result != ir::Kind::Void) {
			vm::Slot a{}, b{};
			CHECK(vm::take_job_result(owner.heap(), job.result, wire, a, ir::NONE, {}));
			CHECK(vm::take_job_result(owner.heap(), job.result, local, b, ir::NONE, {}));
			CHECK(a.bits == b.bits && a.bits == (job.result == ir::Kind::I32 ? 42 : args[0].bits));
			CHECK(!vm::take_job_result(owner.heap(), ir::Kind::Str, local, b, ir::NONE, {}));
			bytes.scalar.kind = ir::Kind::Obj;
			CHECK(!worker.execute(7, bytes).error.empty());
		}
	}
	return check::finish();
}
