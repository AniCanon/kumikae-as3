// Two native lanes must enter the same kernel before either can leave its first iteration.
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "parallel_loop.h"

#include <thread>

using namespace kas3;

int main() {
	Compilation compilation;
	compilation.add("Kernel.as", R"AS(package {
		import kumikae.concurrent.AtomicInt;
		public class Kernel {
			public function make(gate:AtomicInt):Function {
				return function(i:int):void {
					gate.add(1);
					while (gate.load() < 2) {}
				};
			}
		}
	})AS");
	compilation.check();
	CHECK_EQ(compilation.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(compilation, &module));
	if (check::failures()) return check::finish();
#if !defined(__EMSCRIPTEN__)
	if (std::thread::hardware_concurrency() > 2) {
		vm::StandaloneOutput output;
		vm::Interpreter owner(module, output);
		auto *kernel = owner.construct(module.entry_class);
		auto cell = std::make_shared<std::atomic<int32_t>>(0);
		vm::Slot gate, closure;
		gate.p = vm::new_atomic(owner.heap().atomic_class, cell);
		CHECK(owner.call_method(kernel, "make", &gate, 1, &closure));
		auto *callback = static_cast<vm::Object *>(closure.p);
		const uint32_t index = vm::own_field(callback, ir::FUNCTION_INDEX).u;
		auto *env = static_cast<vm::Object *>(vm::own_field(callback, ir::FUNCTION_FIRST).p);
		vm::ParallelLoop loop(module, 2000);
		CHECK_EQ(loop.run(index, 64, vm::capture_environment(module, env)), std::string());
		CHECK_EQ(cell->load(), 64);
		owner.release_object(callback);
		owner.release_object(static_cast<vm::Object *>(gate.p));
		owner.release_object(kernel);
	}
#endif
	return check::finish();
}
