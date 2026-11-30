#include "async_protocol.h"
#include "builtins.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "reload.h"

using namespace kas3;

namespace {
struct Output : vm::NoEngine, vm::Output {
	vm::Interpreter *vm = nullptr;
	vm::Object *deleting = nullptr;
	void print(std::string_view text) override {
		if (text == "delete owner" && vm && deleting) vm->cancel_owned_tasks(deleting);
	}
	void error(std::string_view text) override { CHECK_EQ(std::string(text), std::string()); }
};

void suspended_chain(const ir::Module &module) {
	uint32_t factory = ir::NONE;
	for (uint32_t i = 0; i < module.functions.size(); ++i) {
		if (module.functions[i].name == "Owner/chain") factory = i;
	}
	CHECK(factory != ir::NONE);
	if (factory == ir::NONE) return;
	// Every branch must register with the owner before it can return. No branch benefits from
	// spilling its temporaries and re-entering the continuation partway through the first call.
	const auto &code = module.functions[factory].code;
	CHECK(!code.empty() && code.front().op == ir::Op::New);
	bool typed_recursive_call = false;
	for (const auto &fn : module.functions) {
		if (fn.name.find("$task:Owner/chain#") != 0 || fn.name.find("/resume") == std::string::npos) continue;
		for (const auto &in : fn.code) {
			if (in.op == ir::Op::Call && in.b == factory) typed_recursive_call = true;
		}
	}
	CHECK(typed_recursive_call);
	Output output;
	vm::Interpreter vm(module, output);
	auto *owner = vm.construct(module.entry_class, &output);
	vm::Slot depth{}, task{};
	depth.i = 8;
	CHECK(vm.call_method(owner, "chain", &depth, 1, &task));
	auto *frame = static_cast<vm::Object *>(task.p);
	CHECK(frame && vm::own_field(frame, ir::async_protocol::STATUS).i == ir::async_protocol::PENDING);
	if (frame) {
		vm.finish_standalone_tasks(true);
		CHECK_EQ(vm::own_field(frame, ir::async_protocol::RESULT).i, 8);
		vm.release_object(frame);
	}
	vm.release_object(owner);
}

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

void timed_out_resume(const ir::Module &p_module) {
	struct Clock : vm::NoEngine, vm::Output, vm::Clock {
		double at = 0;
		double now() override { return 0; }
		double local_offset(double) override { return 0; }
		double elapsed() override { return at += 10; }
		std::vector<std::string> errors;
		void print(std::string_view) override {}
		void error(std::string_view message) override { errors.emplace_back(message); }
	} host;
	vm::Interpreter vm(p_module, host);
	vm.set_time_limit(100);
	auto *owner = vm.construct(p_module.entry_class, &host);
	vm::Slot run{}, bad{}, observer{};
	run.b = true;
	CHECK(vm.call_method(owner, "limited", &run, 1, &bad));
	CHECK(vm.call_method(owner, "observe", &bad, 1, &observer));
	vm.drain_tasks();
	CHECK_EQ(vm::own_field(static_cast<vm::Object *>(bad.p), ir::async_protocol::STATUS).i, ir::async_protocol::FAILED);
	CHECK_EQ(vm::own_field(static_cast<vm::Object *>(observer.p), ir::async_protocol::RESULT).b, true);
	vm.cancel_owned_tasks(owner);
	vm.discard(ir::Kind::Obj, bad);
	vm.discard(ir::Kind::Obj, observer);
	vm.release_object(owner);
	auto *next_owner = vm.construct(p_module.entry_class, &host);
	run.b = false;
	vm::Slot clean{};
	CHECK(vm.call_method(next_owner, "limited", &run, 1, &clean));
	vm.drain_tasks();
	CHECK_EQ(vm::own_field(static_cast<vm::Object *>(clean.p), ir::async_protocol::RESULT).i, 11);
	vm.discard(ir::Kind::Obj, clean);
	vm.release_object(next_owner);
	CHECK(host.errors.empty());
}

void reentrant_delete(const ir::Module &p_module) {
	Output output;
	vm::Interpreter vm(p_module, output);
	output.vm = &vm;
	output.deleting = vm.construct(p_module.entry_class, &output);
	vm::Slot task{};
	CHECK(vm.call_method(output.deleting, "deleting", nullptr, 0, &task));
	auto *frame = static_cast<vm::Object *>(task.p);
	CHECK_EQ(vm::own_field(frame, ir::async_protocol::RESULT).i, -7);
	vm.release_object(frame);
	vm.release_object(output.deleting);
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
		public async function limited(spin:Boolean):int {
			await Task.delay(0);
			while (spin) {}
			return 11;
		}
		public async function observe(task:Task.<int>):Boolean {
			try { await task; } catch (e:Error) { return e.message.indexOf("1502") >= 0; }
			return false;
		}
		public final async function chain(depth:int):int {
			if (depth == 1) { await Task.delay(0); return 1; }
			return 1 + await chain(depth - 1);
		}
		private static async function instantValue():int { return 7; }
		public async function deleting():int {
			trace("delete owner");
			try { return await instantValue(); } catch (c:Cancelled) { return -7; }
		}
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
	timed_out_resume(module);
	suspended_chain(module);
	reentrant_delete(module);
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
