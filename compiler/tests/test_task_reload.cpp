#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "reload.h"

using namespace kas3;

namespace {

struct Host : vm::Output, vm::Clock {
	std::vector<std::string> lines;
	double time = 0;
	void print(std::string_view p_message) override { lines.emplace_back(p_message); }
	void error(std::string_view p_message) override { lines.emplace_back(p_message); }
	double elapsed() override { return time; }
	double now() override { return time; }
	double local_offset(double) override { return 0; }
};

ir::Module build(int p_value) {
	Compilation source;
	source.add("Scene.as", "package { public class Scene {"
			" public function Scene() { watch(); }"
			" private async function watch():void { try { trace(await fetch()); } catch (c:Cancelled) { trace('cancelled'); } }"
			" public async function fetch():int { await Task.delay(1); return " + std::to_string(p_value) + "; }"
			"} }");
	source.check();
	ir::Module result;
	CHECK(ir::lower(source, &result));
	CHECK_EQ(source.format_diagnostics(false), std::string());
	return result;
}

void reload(int p_new_value) {
	Host host;
	auto before = build(5);
	auto after = build(p_new_value);
	vm::Interpreter old(before, host);
	vm::Interpreter fresh(after, host);
	CHECK(old.run_program());
	CHECK(host.lines.empty());
	{
		vm::Reload moving(old, fresh);
		moving.globals({});
		CHECK(moving.tasks());
		CHECK(moving.missing().empty());
	}
	host.time = 1001;
	fresh.drain_tasks();
	CHECK(!host.lines.empty());
	if (!host.lines.empty()) CHECK_EQ(host.lines.back(), std::string(p_new_value == 5 ? "5" : "cancelled"));
}

void timer_after_idle() {
	Host host;
	auto module = build(5);
	vm::Interpreter vm(module, host);
	auto *scene = vm.construct(module.entry_class);
	host.time = 1000;
	vm.drain_tasks();
	CHECK_EQ(host.lines.size(), size_t(1));
	host.time = 60000;
	vm::Slot result{};
	CHECK(vm.call_method(scene, "fetch", nullptr, 0, &result));
	vm.drain_tasks();
	CHECK(vm.next_task_delay() > 0.99);
	vm.release_object(static_cast<vm::Object *>(result.p));
	vm.release_object(scene);
}

} // namespace

int main() {
	reload(5);
	reload(6);
	timer_after_idle();
	return check::finish();
}
