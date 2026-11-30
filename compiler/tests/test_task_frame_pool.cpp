#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"

using namespace kas3;

namespace {
struct Output : vm::Output {
	void print(std::string_view) override {}
	void error(std::string_view) override {}
};

ir::Module program() {
	Compilation source;
	source.add("Scene.as", R"AS(package {
		public class Scene {
			public async function count(x:int, pause:Boolean):int {
				var saved:String = "held";
				if (pause) await Task.delay(0);
				return saved.length + x;
			}
			public async function other(x:int):int { return x; }
		}
	})AS");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module));
	return module;
}

void frames(const ir::Module &p_module) {
	Output out;
	vm::Interpreter vm(p_module, out);
	vm::Object *scene = vm.construct(p_module.entry_class);
	vm::Slot args[2]{};
	args[0].i = 4;
	args[1].b = true;
	vm::Slot held{};
	CHECK(vm.call_method(scene, "count", args, 2, &held));
	auto *suspended = static_cast<vm::Object *>(held.p);
	if (!suspended) return;
	args[1].b = false;
	vm::Slot ready{};
	CHECK(vm.call_method(scene, "count", args, 2, &ready));
	auto *first = static_cast<vm::Object *>(ready.p);
	if (!first) return;
	CHECK(first != suspended);
	CHECK_EQ(vm::own_field(first, ir::async_protocol::RESULT).i, 8);
	vm.release_object(first);
	// With just the suspended frame alive, a new call must reuse the retired block.
	// Failing the next real allocation distinguishes recycling from malloc returning the same address.
	vm::fail_allocations(1);
	vm::Slot again{};
	const bool ran = vm.call_method(scene, "count", args, 2, &again);
	vm::fail_allocations(0);
	CHECK(ran);
	if (ran && again.p) {
		auto *reused = static_cast<vm::Object *>(again.p);
		CHECK(reused == first);
		CHECK_EQ(vm::own_field(reused, ir::async_protocol::STATUS).i, ir::async_protocol::FULFILLED);
		CHECK_EQ(vm::own_field(reused, ir::async_protocol::RESULT).i, 8);
		vm.release_object(reused);
	}
	vm.finish_standalone_tasks(true);
	CHECK_EQ(vm::own_field(suspended, ir::async_protocol::RESULT).i, 8);
	vm.release_object(suspended);
	vm.release_object(scene);
}
void stored_results(const ir::Module &p_module) {
	bool found = false;
	for (const auto &fn : p_module.functions) {
		if (fn.name != "Scene/other") continue;
		found = true;
		bool settled = false, resumed = false;
		for (const auto &in : fn.code) {
			settled |= in.op == ir::Op::TaskComplete;
			resumed |= in.op == ir::Op::Call;
		}
		CHECK(settled);
		CHECK(!resumed);
	}
	CHECK(found);
	Output out;
	vm::Interpreter vm(p_module, out);
	vm::Object *scene = vm.construct(p_module.entry_class);
	vm::Slot arg{}, a{}, b{};
	arg.i = 73;
	CHECK(vm.call_method(scene, "other", &arg, 1, &a));
	CHECK(vm.call_method(scene, "other", &arg, 1, &b));
	auto *first = static_cast<vm::Object *>(a.p);
	auto *second = static_cast<vm::Object *>(b.p);
	CHECK(first && second && first != second);
	if (first && second) {
		const auto &layout = p_module.classes[first->klass];
		CHECK_EQ(layout.fields.size(), size_t(ir::async_protocol::COMPLETION_ORDER + 2));
		CHECK(layout.methods == p_module.classes[layout.base].methods);
		CHECK_EQ(vm::own_field(first, ir::async_protocol::RESULT).i, 73);
		CHECK_EQ(vm::own_field(second, ir::async_protocol::STATUS).i, ir::async_protocol::FULFILLED);
		CHECK(vm::own_field(first, ir::async_protocol::COMPLETION_ORDER).bits < vm::own_field(second, ir::async_protocol::COMPLETION_ORDER).bits);
	}
	vm.release_object(first);
	vm.release_object(second);
	vm.release_object(scene);
}
void raw_tasks(const ir::Module &p_module) {
	Output out;
	vm::Interpreter vm(p_module, out);
	uint32_t which = 0;
	while (which < p_module.classes.size() && p_module.classes[which].name != "Task.<int>") ++which;
	CHECK(which < p_module.classes.size());
	if (which == p_module.classes.size()) return;
	constexpr size_t count = 1000;
	std::vector<vm::Object *> batch;
	for (size_t i = 0; i < count; ++i) {
		auto *task = vm.heap().allocate_object(which);
		vm::own_field(task, ir::async_protocol::STATUS).i = ir::async_protocol::FAILED;
		vm::own_field(task, ir::async_protocol::RESULT).i = 91;
		vm::own_field(task, ir::async_protocol::ERROR) = vm::any::string(vm::new_string("old failure"));
		batch.push_back(task);
	}
	for (auto *task : batch) vm.release_object(task);
	batch.clear();
	vm::fail_allocations(1);
	bool clean = true;
	for (size_t i = 0; i < count; ++i) {
		auto *task = vm.heap().allocate_object(which);
		if (!task) break;
		batch.push_back(task);
		clean &= vm::own_field(task, ir::async_protocol::STATUS).i == ir::async_protocol::PENDING &&
				vm::own_field(task, ir::async_protocol::RESULT).i == 0 &&
				vm::own_field(task, ir::async_protocol::ERROR).bits == vm::any::undefined().bits;
	}
	vm::fail_allocations(0);
	CHECK_EQ(batch.size(), count);
	CHECK(clean);
	for (auto *task : batch) vm.release_object(task);
}

void caps(const ir::Module &p_module) {
	Output out;
	vm::Interpreter vm(p_module, out);
	size_t which = 0;
	while (which < p_module.classes.size() && p_module.classes[which].name.find("$task:Scene/count#") != 0) ++which;
	CHECK(which < p_module.classes.size());
	if (which == p_module.classes.size()) return;
	auto &heap = vm.heap();
	std::vector<vm::Object *> batch;
	const size_t live = vm::live_objects();
	for (size_t i = 0; i < 40; ++i) batch.push_back(heap.allocate_object(static_cast<uint32_t>(which)));
	for (auto *task : batch) heap.release_object(task);
	CHECK_EQ(vm::live_objects(), live);
	batch.clear();
	vm::fail_allocations(1);
	for (size_t i = 0; i < 40; ++i) {
		auto *frame = heap.allocate_object(static_cast<uint32_t>(which));
		if (!frame) break;
		batch.push_back(frame);
	}
	vm::fail_allocations(0);
	CHECK_EQ(batch.size(), size_t(32));
	for (auto *task : batch) heap.release_object(task);
	heap.collector.collect();
	CHECK_EQ(vm::live_objects(), live);
}
} // namespace

int main() {
	const auto module = program();
	const auto objects = vm::live_objects(), strings = vm::live_strings();
	frames(module);
	stored_results(module);
	caps(module);
	raw_tasks(module);
	CHECK_EQ(vm::live_objects(), objects);
	CHECK_EQ(vm::live_strings(), strings);
	return check::finish();
}
