#include "any.h"
#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"

using namespace kas3;

namespace {
struct Output : vm::Output {
	void print(std::string_view) override {}
	void error(std::string_view p_message) override { CHECK_EQ(p_message, std::string_view{}); }
};

uint32_t function(const ir::Module &p_module, std::string_view p_name, bool p_start) {
	const std::string prefix = "$task:" + std::string(p_name) + "#";
	for (uint32_t i = 0; i < p_module.functions.size(); ++i) {
		const auto &name = p_module.functions[i].name;
		if (p_start ? name.find(prefix) == 0 && name.substr(name.rfind('/') + 1) == "start" : name == p_name) return i;
	}
	return ir::NONE;
}

void try_start(vm::Interpreter &p_vm, const ir::Module &p_module, vm::Object *p_game, std::string_view p_name) {
	const uint32_t index = function(p_module, p_name, true);
	CHECK(index != ir::NONE);
	if (index == ir::NONE) return;
	vm::Slot args[2]{}, result{};
	args[0].p = p_game;
	// Omit the optional argument. Even the path through try/finally can finish with no Task block.
	vm::fail_allocations(1);
	const bool ran = p_vm.call_function(index, args, 1, &result);
	vm::fail_allocations(0);
	CHECK(ran);
	CHECK_EQ(result.bits, vm::any::integer(42).bits);
	if (ran) p_vm.discard(ir::Kind::Any, result);
}
} // namespace

int main() {
	Compilation source;
	source.add("Values.as", R"AS(package { public class Values {
		private async function optional(n:int = 40):int { try { return n + 2; } finally {} }
		private async function dynamicValue():* { return 42; }
		private async function conditional(pause:Boolean = false):int {
			try { if (pause) await Task.delay(0); return 42; } finally {}
		}
		public async function prewarm():int { return 42; }
		private async function local():int { var child:Task.<int> = prewarm(); return await child; }
		private async function noPause(n:int):int { if (n < 0) throw new Error("negative"); return n + 2; }
		public async function drive():int { return await optional() + int(await dynamicValue()) + await conditional() + await local(); }
	} })AS");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string{});
	ir::Module module;
	CHECK(ir::lower(source, &module));
	Output out;
	vm::Interpreter vm(module, out);
	auto *game = vm.construct(module.entry_class);
	CHECK(game);
	if (game) {
		try_start(vm, module, game, "Values/optional");
		try_start(vm, module, game, "Values/dynamicValue");
		try_start(vm, module, game, "Values/conditional");
		vm::Slot warm{};
		CHECK(vm.call_method(game, "prewarm", nullptr, 0, &warm));
		vm.release_object(static_cast<vm::Object *>(warm.p));
		try_start(vm, module, game, "Values/local"); // Only the already recycled child needs a Task.
		const auto index = function(module, "Values/noPause", false);
		CHECK(index != ir::NONE);
		bool separate_resume = false;
		for (const auto &fn : module.functions) {
			if (fn.name.find("$task:Values/noPause#") == 0 && fn.name.find("/resume") != std::string::npos) separate_resume = true;
		}
		CHECK(!separate_resume);
		vm.release_object(game);
	}
	return check::finish();
}
