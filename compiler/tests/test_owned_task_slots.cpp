#include "async_protocol.h"
#include "builtins.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "reload.h"

using namespace kas3;

namespace {
struct Output : vm::NoEngine, vm::Output {
	void print(std::string_view) override {}
	void error(std::string_view text) override { CHECK_EQ(std::string(text), std::string()); }
};

void cancel_owners(const ir::Module &p_module) {
	Output output;
	vm::Interpreter vm(p_module, output);
	auto *first = vm.construct(p_module.entry_class, &output);
	auto *second = vm.construct(p_module.entry_class, &output);
	auto launch = [&](vm::Object *owner, int id) {
		vm::Slot argument{}, task{};
		argument.i = id;
		CHECK(vm.call_method(owner, "work", &argument, 1, &task));
		return static_cast<vm::Object *>(task.p);
	};
	auto *a = launch(first, 1), *b = launch(first, 2), *c = launch(first, 3);
	auto *d = launch(second, 4);
	vm.cancel_task(b);
	vm.drain_tasks();
	CHECK_EQ(vm::own_field(b, ir::async_protocol::RESULT).i, -2);
	vm.cancel_owned_tasks(first);
	CHECK_EQ(vm::own_field(a, ir::async_protocol::RESULT).i, -1);
	CHECK_EQ(vm::own_field(c, ir::async_protocol::RESULT).i, -3);
	CHECK_EQ(vm::own_field(d, ir::async_protocol::STATUS).i, ir::async_protocol::PENDING);
	auto *e = launch(first, 5);
	vm.cancel_owned_tasks(second);
	CHECK_EQ(vm::own_field(d, ir::async_protocol::RESULT).i, -4);
	CHECK_EQ(vm::own_field(e, ir::async_protocol::STATUS).i, ir::async_protocol::PENDING);
	vm.cancel_owned_tasks(first);
	CHECK_EQ(vm::own_field(e, ir::async_protocol::RESULT).i, -5);
	for (auto *object : { a, b, c, d, e, first, second }) vm.release_object(object);
}

void reload_owners(const ir::Module &p_module) {
	Output output;
	vm::Interpreter before(p_module, output), after(p_module, output);
	auto *old_owner = before.construct(p_module.entry_class, &output);
	vm::Slot id{}, task{};
	id.i = 42;
	CHECK(before.call_method(old_owner, "work", &id, 1, &task));
	{
		vm::Reload move(before, after);
		auto *owner = move.object(old_owner);
		auto *frame = move.object(static_cast<vm::Object *>(task.p));
		CHECK(owner && frame && move.tasks());
		if (owner && frame) {
			after.cancel_owned_tasks(owner);
			CHECK_EQ(vm::own_field(frame, ir::async_protocol::RESULT).i, -42);
		}
		if (frame) after.release_object(frame);
		if (owner) after.release_object(owner);
	}
	before.cancel_owned_tasks(old_owner);
	before.release_object(static_cast<vm::Object *>(task.p));
	before.release_object(old_owner);
}
} // namespace

int main() {
	Compilation source;
	source.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	source.add("Owner.as", R"(package { import godot.Node; public class Owner extends Node {
		public async function work(id:int):int {
			try { await Task.delay(60); } catch (c:Cancelled) { return -id; }
			return id;
		}
	} })");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module));
	const auto live = vm::live_objects();
	cancel_owners(module);
	reload_owners(module);
	bool indexed = false;
	for (auto &klass : module.classes) {
		if (klass.name.find("$task:Owner/work#") != 0) continue;
		if (klass.fields.back().name == "$ownerSlot") {
			indexed = true;
			klass.fields.pop_back(); // Previously compiled frames have no scheduler slot.
		}
	}
	CHECK(indexed);
	cancel_owners(module);
	reload_owners(module);
	CHECK_EQ(vm::live_objects(), live);
	return check::finish();
}
