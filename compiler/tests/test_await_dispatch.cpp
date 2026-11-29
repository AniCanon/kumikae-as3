#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "reload.h"
#include "lower.h"

using namespace kas3;

namespace {
ir::Module program(bool p_subclass) {
	Compilation source;
	std::string code = R"(package {
		public class Dispatch {
			public async function viaClass(x:Base):int { return await x.compute(1); }
			public async function viaInterface(x:IWork):int { await Task.delay(0); return await x.compute(2); }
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
	if (p_subclass) code += "class External extends Base { override public async function compute(x:int):int { return x + 9; } }";
	source.add("Dispatch.as", code);
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module, ir::LowerMode::Library));
	return module;
}

bool dispatch(const ir::Module &p_module, const char *p_method, ir::Op p_op) {
	const std::string prefix = std::string("$task:Dispatch/") + p_method + "#";
	for (const auto &fn : p_module.functions) {
		if (fn.name.find(prefix) != 0 || fn.name.find("/resume") == std::string::npos) continue;
		for (const auto &in : fn.code) {
			if (in.op == p_op && (in.op != ir::Op::Call || p_module.functions[in.b].name == "Base/compute$immediate")) return true;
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
	CHECK(dispatch(changed, "viaClass", ir::Op::CallVirtual));
	CHECK(dispatch(changed, "viaInterface", ir::Op::CallInterface));
	CHECK(dispatch(changed, "fresh", ir::Op::Call));
	CHECK(dispatch(changed, "local", ir::Op::Call));
	CHECK(dispatch(changed, "mutable", ir::Op::CallInterface));
	check_external(changed);
	check_reload(initial, initial, false);
	check_reload(initial, changed, true);
	CHECK_EQ(vm::live_objects(), size_t(0));
	return check::finish();
}
