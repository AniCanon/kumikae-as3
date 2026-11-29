#include "builtins.h"
#include "check.h"
#include "ir_binary.h"
#include "lower.h"

using namespace kas3;

int main() {
	Compilation source;
	source.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	source.add("Probe.as", R"AS(package {
		import godot.*;
		public class Probe extends Node {
			public async function wait():int {
				var child:Node = await childEnteredTree;
				await treeEntered;
				return child.getChildCount();
			}
		}
	})AS");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module, ir::LowerMode::Library));
	size_t registrations = 0, reads = 0, child_tasks = 0;
	for (const auto &fn : module.functions) {
		if (fn.name.find("$task:Probe/wait#") != 0) continue;
		for (const auto &in : fn.code) {
			const std::string name = ir::op_name(in.op);
			registrations += name == "TaskSignalWait";
			reads += name == "TaskSignalRead";
			child_tasks += in.op == ir::Op::New && module.classes[in.b].name.find("Task") == 0;
		}
	}
	CHECK_EQ(registrations, size_t(2));
	CHECK_EQ(reads, size_t(2));
	CHECK_EQ(child_tasks, size_t(0));
	const auto bytes = ir::write_binary(module);
	ir::Module read;
	CHECK(!ir::read_binary(bytes.data(), bytes.size(), &read));
	return check::finish();
}
