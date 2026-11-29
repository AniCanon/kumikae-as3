#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "reload.h"
#include "lower.h"

using namespace kas3;

namespace {
ir::Module program(bool p_subclass, bool p_may_wait = false) {
	Compilation source;
	std::string code = R"(package {
		public class Dispatch {
			public async function viaClass(x:Base):int { return await x.compute(1); }
			public async function viaInterface(x:IWork):int { await Task.delay(0); return await x.compute(2); }
			public async function viaNow(x:IWork):int { return await x.compute(1); }
			public async function stored(x:IWork):int { var t:Task.<int> = x.compute(1); return await t; }
			public async function fresh():int { return await new Base().compute(3); }
			public async function local():int { const x:IWork = new Child(); return await x.compute(4); }
			public async function mutable(x:IWork):int { var item:IWork = new Base(); item = x; return await item.compute(5); }
		}
	}
	interface IWork { async function compute(x:int):int; }
	interface IChild extends IWork {}
	class Base implements IChild { public async function compute(x:int):int { return x + 1; } }
	class Child extends Base {})";
	if (p_subclass) {
		code += "class External extends Base { override public async function compute(x:int):int {";
		if (p_may_wait) code += "if (x < 0) await Task.delay(0);";
		code += " return x + 9; } }";
	}
	source.add("Dispatch.as", code);
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module, ir::LowerMode::Library));
	return module;
}

bool dispatch(const ir::Module &p_module, const char *p_method, ir::Op p_op, bool p_await_slot = false) {
	const std::string factory = std::string("Dispatch/") + p_method;
	const std::string prefix = "$task:" + factory + "#";
	for (const auto &fn : p_module.functions) {
		if (fn.name != factory && fn.name.compare(0, prefix.size(), prefix) != 0) continue;
		for (const auto &in : fn.code) {
			if (in.op != p_op) continue;
			if (p_await_slot) {
				if (p_module.interface_methods.at(in.b).find("$await:") == 0) return true;
			} else if (in.op != ir::Op::Call || p_module.functions[in.b].name == "Base/compute$immediate") return true;
		}
	}
	return false;
}

struct Quiet : vm::Output {
	void print(std::string_view) override {}
	void error(std::string_view p_message) override { CHECK_EQ(p_message, std::string_view()); }
};

vm::Object *construct(vm::Interpreter &p_vm, const ir::Module &p_module, std::string_view p_name) {
	for (uint32_t i = 0; i < p_module.classes.size(); ++i) {
		if (p_module.classes[i].name == p_name) return p_vm.construct(i);
	}
	return nullptr;
}

// Godot may supply an implementation with no AS3 construction site.
void check_external(const ir::Module &p_module) {
	Quiet output;
	vm::Interpreter vm(p_module, output);
	auto *caller = construct(vm, p_module, "Dispatch");
	auto *receiver = construct(vm, p_module, "External");
	CHECK(caller && receiver);
	if (!caller || !receiver) return;
	vm::Slot arg{}, result{};
	arg.p = receiver;
	CHECK(vm.call_method(caller, "viaInterface", &arg, 1, &result));
	vm.finish_standalone_tasks(true);
	auto *task = static_cast<vm::Object *>(result.p);
	CHECK(task && vm::own_field(task, ir::async_protocol::STATUS).i == ir::async_protocol::FULFILLED);
	if (task) CHECK_EQ(vm::own_field(task, ir::async_protocol::RESULT).i, 11);
	vm.release_object(task);
	vm.release_object(receiver);
	vm.release_object(caller);
}

// A real Task receives a sequence number when it settles. Consecutive exposed results mean the
// dynamic call on the immediate path settled only the caller and created no child Task.
void check_immediate_tasks(const ir::Module &p_module) {
	Quiet output;
	vm::Interpreter vm(p_module, output);
	auto *caller = construct(vm, p_module, "Dispatch");
	uint64_t previous = 0;
	for (const char *method : { "viaClass", "viaNow" }) {
		for (const char *name : { "Base", "External" }) {
			auto *receiver = construct(vm, p_module, name);
			vm::Slot arg{}, result{};
			arg.p = receiver;
			CHECK(vm.call_method(caller, method, &arg, 1, &result));
			auto *outer = static_cast<vm::Object *>(result.p);
			CHECK(outer && vm::own_field(outer, ir::async_protocol::STATUS).i == ir::async_protocol::FULFILLED);
			if (outer) {
				uint64_t order = vm::own_field(outer, ir::async_protocol::COMPLETION_ORDER).bits;
				if (previous) CHECK_EQ(order, previous + 1);
				previous = order;
			}
			vm.release_object(outer);
			vm.release_object(receiver);
		}
	}
	vm.release_object(caller);
}

void check_reload(const ir::Module &p_before, const ir::Module &p_after, bool p_changed) {
	Quiet output;
	vm::Interpreter before(p_before, output), after(p_after, output);
	auto *caller = construct(before, p_before, "Dispatch");
	auto *receiver = construct(before, p_before, "Base");
	CHECK(caller && receiver);
	if (!caller || !receiver) return;
	vm::Slot arg{}, result{};
	arg.p = receiver;
	CHECK(before.call_method(caller, "viaInterface", &arg, 1, &result));
	auto *task = static_cast<vm::Object *>(result.p);
	CHECK(task && vm::own_field(task, ir::async_protocol::STATUS).i == ir::async_protocol::PENDING);
	vm::Reload reload(before, after);
	vm::Object *moved = reload.object(task);
	CHECK(moved && reload.tasks());
	if (moved) {
		reload.commit_task_waits();
		after.finish_standalone_tasks(true);
		CHECK_EQ(vm::own_field(moved, ir::async_protocol::STATUS).i, p_changed ? ir::async_protocol::FAILED : ir::async_protocol::FULFILLED);
		if (!p_changed) CHECK_EQ(vm::own_field(moved, ir::async_protocol::RESULT).i, 3);
		after.release_object(moved);
	}
	before.release_object(task);
	before.release_object(receiver);
	before.release_object(caller);
}
} // namespace

int main() {
	const auto initial = program(false);
	CHECK(dispatch(initial, "viaClass", ir::Op::Call));
	CHECK(dispatch(initial, "viaInterface", ir::Op::Call));
	CHECK(dispatch(initial, "stored", ir::Op::CallInterface));
	const auto changed = program(true);
	CHECK(dispatch(changed, "viaClass", ir::Op::CallInterface, true));
	CHECK(dispatch(changed, "viaInterface", ir::Op::CallInterface, true));
	CHECK(dispatch(changed, "fresh", ir::Op::Call));
	CHECK(dispatch(changed, "local", ir::Op::Call));
	CHECK(dispatch(changed, "mutable", ir::Op::CallInterface, true));
	check_external(changed);
	check_immediate_tasks(changed);
	check_immediate_tasks(program(true, true));
	check_reload(initial, initial, false);
	check_reload(initial, changed, true);
	CHECK_EQ(vm::live_objects(), size_t(0));
	return check::finish();
}
