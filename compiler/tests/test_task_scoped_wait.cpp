#include "check.h"
#include "generate.h"
#include "interpreter.h"
#include "ir_binary.h"
#include "lower.h"

using namespace kas3;

namespace {
struct Host : vm::Output {
	std::vector<std::string> lines;
	void print(std::string_view p_line) override { lines.emplace_back(p_line); }
	void error(std::string_view p_line) override { lines.emplace_back(p_line); }
};
}

int main() {
	Compilation source;
	source.add("Parent.as", R"AS(package { public class Parent {
		private var active:Task;
		public function start():void { active = run(); stop(); }
		public function shared():void {
			var t:Task = Task.delay(0.01);
			watch("first", t);
			var middle:Task = watch("middle", t);
			watch("last", t);
			middle.cancel();
		}
		private async function watch(name:String, shared:Task):void {
			try { await shared; trace(name); }
			catch (c:Cancelled) { trace(name, "cancelled"); }
		}
		private async function later():int {
			try { await Task.delay(5); trace("orphan"); return 1; }
			finally { trace("child cleaned"); }
		}
		private async function run():void {
			try { await later(); }
			catch (c:Cancelled) { trace("caught"); await Task.delay(0); trace("finished"); }
		}
		private async function stop():void { await Task.delay(0); active.cancel(); }
	} })AS");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module));
	size_t scoped = 0;
	for (const auto &fn : module.functions) {
		for (const auto &in : fn.code) {
			if (std::string_view(ir::op_name(in.op)) == "TaskWaitScoped") ++scoped;
		}
	}
	CHECK(scoped > 0);
	const auto native = backend_cpp::generate(module);
	bool direct_read = false;
	for (const auto &file : native.files) {
		if (file.text.find("ready_task_read(c,") != std::string::npos) direct_read = true;
	}
	CHECK(direct_read);
	const auto bytes = ir::write_binary(module);
	ir::Module loaded;
	CHECK(!ir::read_binary(bytes.data(), bytes.size(), &loaded));
	Host host;
	{
		vm::Interpreter vm(loaded, host);
		auto *scene = vm.construct(loaded.entry_class);
		CHECK(scene);
		if (scene) {
			CHECK(vm.call_method(scene, "start", nullptr, 0, nullptr));
			vm.finish_standalone_tasks(true);
			CHECK((host.lines == std::vector<std::string>{ "caught", "finished", "child cleaned" }));
			host.lines.clear();
			CHECK(vm.call_method(scene, "shared", nullptr, 0, nullptr));
			vm.finish_standalone_tasks(true);
			CHECK((host.lines == std::vector<std::string>{ "middle cancelled", "first", "last" }));
			vm.release_object(scene);
		}
	}
	return check::finish();
}
