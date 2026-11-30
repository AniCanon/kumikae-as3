#include "any.h"
#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "ir_binary.h"
#include "lower.h"
#include "reload.h"

using namespace kas3;

namespace {
struct Output : vm::Output {
	void print(std::string_view) override {}
	void error(std::string_view p_line) override { CHECK_EQ(p_line, std::string_view()); }
};

ir::Module program() {
	Compilation source;
	source.add("Start.as", R"AS(package { public class Start {
		private var calls:int;
		private async function same(x:int):int { return x + 0; }
		public final async function result(x:int, pause:Boolean):int {
			var offset:int = ++calls;
			if (pause) await Task.delay(0);
			return await same(x) + offset;
		}
		public async function run():int { return await result(1, false); }
	} })AS");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module));
	const auto bytes = ir::write_binary(module);
	ir::Module loaded;
	CHECK(!ir::read_binary(bytes.data(), bytes.size(), &loaded));
	return loaded;
}

void check_first_resume(const ir::Module &p_module, uint32_t p_start) {
	Output out;
	vm::Interpreter vm(p_module, out);
	vm::Object *scene = vm.construct(p_module.entry_class);
	CHECK(scene);
	if (!scene) return;
	vm::Slot args[3]{};
	args[0].p = scene;
	args[1].i = 10;
	// The first call has no recycled frame and cannot allocate one. Its body must succeed on the stack.
	vm::Slot value{};
	vm::fail_allocations(1);
	const bool called = vm.call_function(p_start, args, 3, &value);
	vm::fail_allocations(0);
	CHECK(called);
	CHECK_EQ(value.bits, vm::any::integer(11).bits);
	args[2].b = true;
	CHECK(vm.call_function(p_start, args, 3, &value));
	CHECK(vm::any::tag(value) == vm::AnyTag::Object);
	if (vm::any::tag(value) == vm::AnyTag::Object) {
		auto *task = static_cast<vm::Object *>(vm::any::pointer(value));
		CHECK_EQ(vm::own_field(task, ir::async_protocol::STATUS).i, ir::async_protocol::PENDING);
		vm::Interpreter fresh(p_module, out);
		vm::Reload move(vm, fresh);
		vm::Object *migrated = move.object(task);
		CHECK(migrated);
		CHECK(move.tasks());
		fresh.finish_standalone_tasks(true);
		if (migrated) {
			CHECK_EQ(vm::own_field(migrated, ir::async_protocol::STATUS).i, ir::async_protocol::FULFILLED);
			CHECK_EQ(vm::own_field(migrated, ir::async_protocol::RESULT).i, 12);
			fresh.release_object(migrated);
		}
		vm.discard(ir::Kind::Any, value);
	}
	vm.release_object(scene);
}
} // namespace

int main() {
	const auto module = program();
	const auto objects = vm::live_objects(), strings = vm::live_strings();
	uint32_t start = ir::NONE;
	for (uint32_t i = 0; i < module.functions.size(); ++i) {
		const auto &name = module.functions[i].name;
		if (name.find("$task:Start/result#") == 0 && name.find("/start") != std::string::npos) start = i;
	}
	CHECK(start != ir::NONE);
	if (start != ir::NONE) check_first_resume(module, start);
	CHECK_EQ(vm::live_objects(), objects);
	CHECK_EQ(vm::live_strings(), strings);
	return check::finish();
}
