#include "check.h"
#include "async_protocol.h"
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

void reload_unwinding_cleanup() {
	Compilation source;
	source.add("Test.as", R"(package { public class Test {
		public function Test() { work(); }
		private function fail():void { throw "during cleanup"; }
		private async function work():void {
			try { fail(); } finally { await Task.delay(1); }
		}
	} })");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	Host host;
	vm::Interpreter old(module, host), fresh(module, host);
	CHECK(old.run_program());
	{
		vm::Reload migration(old, fresh);
		migration.globals({});
		CHECK(migration.tasks());
		migration.commit_task_waits();
	}
	host.time = 1001;
	fresh.drain_tasks();
	CHECK_EQ(host.lines.size(), size_t(1));
	if (!host.lines.empty()) CHECK(host.lines.front().find("at Test/fail()[Test.as:3]") != std::string::npos);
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

void overlapping_groups() {
	Compilation source;
	source.add("Scene.as", R"(package { public class Scene {
		public function Scene() { watch(); }
		private async function value(n:int):int { await Task.delay(1); return n; }
		private async function watch():void {
			var a:Task.<int> = value(6);
			var b:Task.<int> = value(8);
			var list:Vector.<Task.<int>> = new <Task.<int>>[a, a, b];
			var race:Task.<int> = Task.any(list);
			var all:Task.<Vector.<int>> = Task.all(list);
			var shared:Task.<Vector.<int>> = Task.all(new <Task.<int>>[b, a]);
			var nested:Task.<Vector.<int>> = Task.all(new <Task.<int>>[race, a]);
			trace(await race, (await all).join(","), (await shared).join(","), (await nested).join(","));
		}
	} })");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	if (check::failures()) return;
	Host host;
	vm::Interpreter old(module, host), fresh(module, host);
	CHECK(old.run_program());
	CHECK(host.lines.empty());
	{
		vm::Reload moving(old, fresh);
		CHECK(moving.tasks());
		CHECK(moving.missing().empty());
	}
	host.time = 1001;
	fresh.drain_tasks();
	CHECK_EQ(host.lines.size(), size_t(1));
	if (!host.lines.empty()) CHECK_EQ(host.lines.front(), std::string("0 6,6,8 8,6 0,6"));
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

ir::Module iterators(int p_value) {
	Compilation source;
	auto value = std::to_string(p_value);
	source.add("Producer.as", "package { public class Producer {"
			" public function numbers():Sequence.<int> { yield 1; yield " + value + "; }"
			" public async function events():Stream.<int> { await Task.delay(1); yield " + value + "; } } }");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	return module;
}

void reload_iterators(bool p_edited) {
	auto before = iterators(4);
	auto after = iterators(p_edited ? 8 : 4);
	Host host;
	vm::Interpreter old(before, host), fresh(after, host);
	auto *producer = old.construct(before.entry_class);
	vm::Slot sequence{}, stream{}, step{}, first{};
	CHECK(old.call_method(producer, "numbers", nullptr, 0, &sequence));
	CHECK(old.call_method(producer, "events", nullptr, 0, &stream));
	auto *prior_seq = static_cast<vm::Object *>(sequence.p);
	auto *prior_stream = static_cast<vm::Object *>(stream.p);
	CHECK(old.call_function(before.classes[prior_seq->klass].methods[0], &sequence, 1, &first));
	CHECK(first.b);
	CHECK(old.call_function(before.classes[prior_stream->klass].methods[0], &stream, 1, &step));
	auto *old_pull = static_cast<vm::Object *>(step.p);
	vm::Reload moving(old, fresh);
	auto *seq = moving.object(prior_seq);
	auto *events = moving.object(prior_stream);
	auto *pull = moving.object(old_pull);
	CHECK(seq && events && pull);
	CHECK(moving.tasks());
	if (seq && events && pull) {
		host.time = 1001;
		fresh.drain_tasks();
		vm::Slot target{}, more{};
		target.p = seq;
		CHECK(fresh.call_function(after.classes[seq->klass].methods[0], &target, 1, &more));
		CHECK_EQ(more.b, !p_edited);
		if (more.b) CHECK_EQ(vm::own_field(seq, 0).i, 4);
		CHECK_EQ(vm::own_field(pull, ir::async_protocol::STATUS).i, p_edited ? ir::async_protocol::FAILED : ir::async_protocol::FULFILLED);
		CHECK(vm::own_field(pull, ir::async_protocol::COMPLETION_ORDER).bits > 0);
	}
	if (pull) fresh.release_object(pull);
	if (seq) fresh.release_object(seq);
	if (events) fresh.release_object(events);
	old.release_object(old_pull);
	old.release_object(prior_seq);
	old.release_object(prior_stream);
	old.release_object(producer);
}

void deleted_producers() {
	auto before = iterators(4);
	ir::Module after;
	Compilation source;
	source.add("Producer.as", "package { public class Producer {} }");
	source.check();
	CHECK(ir::lower(source, &after));
	std::vector<uint8_t> keep(before.classes.size());
	for (size_t i = 0; i < keep.size(); ++i) {
		const auto &name = before.classes[i].name;
		keep[i] = name == "Stream.<int>" || name == "Sequence.<int>";
	}
	CHECK(vm::Reload::keep_containers(before, keep, &after));
	Host host;
	vm::Interpreter old(before, host), fresh(after, host);
	auto *producer = old.construct(before.entry_class);
	vm::Slot stream{};
	CHECK(old.call_method(producer, "events", nullptr, 0, &stream));
	vm::Reload moving(old, fresh);
	auto *prior = static_cast<vm::Object *>(stream.p);
	auto *terminal = moving.object(prior);
	CHECK(terminal);
	if (terminal) {
		vm::Slot receiver{}, out{};
		receiver.p = terminal;
		CHECK(fresh.call_function(after.classes[terminal->klass].methods[0], &receiver, 1, &out));
		auto *pull = static_cast<vm::Object *>(out.p);
		if (pull) {
			CHECK_EQ(vm::own_field(pull, ir::async_protocol::STATUS).i, ir::async_protocol::FULFILLED);
			CHECK(!vm::own_field(pull, ir::async_protocol::RESULT).b);
			fresh.release_object(pull);
		}
		fresh.release_object(terminal);
	}
	old.release_object(prior);
	old.release_object(producer);
}

} // namespace

int main() {
	reload_unwinding_cleanup();
	reload(5);
	reload(6);
	timer_after_idle();
	overlapping_groups();
	reload_iterators(false);
	reload_iterators(true);
	deleted_producers();
	return check::finish();
}
