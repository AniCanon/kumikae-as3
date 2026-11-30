#include "builtins.h"
#include "check.h"
#include "lower.h"
#include "names.h"

using namespace kas3;

int main() {
	Compilation program;
	program.add("Producer.as", R"(package {
		public class Producer {
			public function values(keep:int):Sequence.<int> {
				var transient:String = "temporary" + keep;
				trace(transient);
				yield keep;
				yield keep + 1;
			}
		}
	})");
	program.check();
	CHECK_EQ(program.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(program, &module, ir::LowerMode::Library));
	size_t frames = 0;
	for (const auto &klass : module.classes) {
		if (klass.name.find("$sequence:") == 0) {
			++frames;
			// Only the parameter survives the suspension: current, state and keep.
			CHECK_EQ(klass.fields.size(), size_t(3));
		}
	}
	CHECK_EQ(frames, size_t(1));
	return check::finish();
}
