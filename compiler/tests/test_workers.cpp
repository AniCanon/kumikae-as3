#include "check.h"
#include "ir_binary.h"
#include "lower.h"
#include "names.h"

using namespace kas3;

int main() {
	Compilation compilation;
	compilation.add("Game.as", R"AS(
package {
	import kumikae.concurrent.Worker;
	public class Game {
		private function reply(id:uint, text:String):void {}
		private function failed(id:uint, trace:String):void {}
		public function start():void {
			var worker:Worker.<int,String> = new Worker.<int,String>(Echo, reply, failed);
			var id:uint = worker.post(1);
			worker.close();
			worker.drain();
		}
	}
}
interface Handler { function onMessage(value:int):String; }
class Echo implements Handler { public function onMessage(value:int):String { return String(value); } }
)AS");
	compilation.check();
	CHECK_EQ(compilation.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(compilation, &module, ir::LowerMode::Library));
	CHECK_EQ(compilation.format_diagnostics(false), std::string());
	std::vector<ir::Op> ops;
	for (const auto &fn : module.functions) {
		for (const auto &in : fn.code) {
			if (in.op == ir::Op::WorkerOpen || in.op == ir::Op::WorkerPost ||
					in.op == ir::Op::WorkerClose || in.op == ir::Op::WorkerDrain) {
				ops.push_back(in.op);
			}
			if (in.op == ir::Op::WorkerOpen) {
				CHECK_EQ(module.classes[in.b].name, std::string("Echo"));
				CHECK_EQ(fn.argument_lists[in.c].size(), size_t{2});
			}
		}
	}
	CHECK((ops == std::vector<ir::Op>{ ir::Op::WorkerOpen, ir::Op::WorkerPost, ir::Op::WorkerClose, ir::Op::WorkerDrain }));
	const auto bytes = ir::write_binary(module);
	ir::Module read;
	CHECK(!ir::read_binary(bytes.data(), bytes.size(), &read));
	Compilation unsafe;
	unsafe.add("Game.as", R"(package { public class Game {
		private static function work():int { return 1; }
		private static function indirect():int { Task.run(work); return 0; }
		private static function job():int { return indirect(); }
		public function Game() { Task.run(job); }
	} })");
	unsafe.check();
	CHECK(!unsafe.has_errors()); // A nested launch also has a lowered-IR safeguard.
	ir::Module rejected;
	CHECK(!ir::lower(unsafe, &rejected));
	CHECK(unsafe.format_diagnostics(false).find("worker code cannot start another worker") != std::string::npos);
	return check::finish();
}
