#include "builtins.h"
#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "reload.h"

using namespace kas3;

namespace {

struct Host : vm::NoEngine, vm::Output {
	std::vector<std::string> events;
	void print(std::string_view p_text) override { events.emplace_back(p_text); }
	void error(std::string_view p_text) override { events.emplace_back(p_text); }
};

ir::Module compile(bool p_owned) {
	Compilation source;
	if (p_owned) source.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	const std::string type = p_owned ? "import godot.Node; public class Producer extends Node" : "public class Producer";
	source.add("Producer.as", "package { " + type + R"( {
		public var cycle:Sequence.<int>;
		public function plain():Sequence.<int> { yield 1; yield 2; }
		public function numbers():Sequence.<int> {
			try { yield 1; yield 2; } finally { trace("closed"); }
		}
		public function loop():Sequence.<int> {
			try { yield 1; } finally { trace(cycle != null); cycle = null; }
		}
		public async function items():Stream.<int> {
			try { yield 1; yield 2; } finally { trace("closed"); }
		}
		public async function delayed():Stream.<int> {
			try { yield 1; } finally { await Task.delay(1); trace("closed"); }
		}
	} })");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module));
	return module;
}

void step(vm::Interpreter &p_vm, vm::Slot p_receiver, bool p_close) {
	const auto *obj = static_cast<vm::Object *>(p_receiver.p);
	const uint32_t f = p_vm.module().classes[obj->klass].methods[p_close ? 1 : 0];
	vm::Slot result{};
	CHECK(p_vm.call_function(f, &p_receiver, 1, &result));
	p_vm.discard(p_vm.module().functions[f].result, result);
}

void drop_at(const ir::Module &p_module, const char *p_method, int p_reads, bool p_close, bool p_owned) {
	Host host;
	vm::Interpreter vm(p_module, host);
	auto *producer = vm.construct(p_module.entry_class, p_owned ? &host : nullptr);
	vm::Slot it{};
	CHECK(vm.call_method(producer, p_method, nullptr, 0, &it));
	for (int i = 0; i < p_reads; ++i) step(vm, it, false);
	if (p_close) step(vm, it, true);
	const bool closed = p_reads == 3 || p_close;
	CHECK_EQ(host.events.size(), size_t(closed));
	vm.discard(ir::Kind::Obj, it);
	vm.collect();
	CHECK_EQ(host.events.size(), size_t(closed));
	if (p_reads == 1 && !closed) CHECK(vm.has_scheduled_work());
	vm.finish_standalone_tasks(true);
	vm.drain_tasks();
	if (p_owned) vm.cancel_owned_tasks(producer);
	CHECK_EQ(host.events.size(), size_t(p_reads != 0));
	if (!host.events.empty()) CHECK_EQ(host.events.front(), std::string("closed"));
	vm.release_object(producer);
}

void immediate_pulls(const ir::Module &p_module) {
	Host host;
	vm::Interpreter vm(p_module, host);
	auto *owner = vm.construct(p_module.entry_class);
	vm::Slot stream{}, one{}, two{}, end{};
	CHECK(vm.call_method(owner, "items", nullptr, 0, &stream));
	const auto method = p_module.classes[static_cast<vm::Object *>(stream.p)->klass].methods[0];
	CHECK(vm.call_function(method, &stream, 1, &one));
	CHECK(vm.call_function(method, &stream, 1, &two));
	CHECK(one.p == two.p); // Both reads were ready, with their own ownership of the same immutable result.
	CHECK(vm.call_function(method, &stream, 1, &end));
	CHECK(end.p != one.p);
	CHECK(vm::own_field(static_cast<vm::Object *>(one.p), ir::async_protocol::RESULT).b);
	CHECK(!vm::own_field(static_cast<vm::Object *>(end.p), ir::async_protocol::RESULT).b);
	for (auto value : { one, two, end, stream }) vm.discard(ir::Kind::Obj, value);
	vm.release_object(owner);
}

void reload_cleanup(const ir::Module &p_module) {
	Host host;
	vm::Interpreter before(p_module, host), after(p_module, host);
	auto *owner = before.construct(p_module.entry_class);
	vm::Slot it{};
	CHECK(before.call_method(owner, "delayed", nullptr, 0, &it));
	step(before, it, false);
	before.discard(ir::Kind::Obj, it);
	before.release_object(owner);
	before.heap().iterators.drain(before); // Hot reload closes abandoned producers with the old source.
	CHECK(host.events.empty());
	{
		vm::Reload moving(before, after);
		CHECK(moving.tasks());
		moving.commit_task_waits();
	}
	after.finish_standalone_tasks(true);
	CHECK_EQ(host.events.size(), size_t(1));
	if (!host.events.empty()) CHECK_EQ(host.events.front(), std::string("closed"));
}

void no_cleanup(const ir::Module &p_module) {
	Host host;
	vm::Interpreter vm(p_module, host);
	auto *owner = vm.construct(p_module.entry_class);
	vm::Slot it{};
	CHECK(vm.call_method(owner, "plain", nullptr, 0, &it));
	step(vm, it, false);
	vm.discard(ir::Kind::Obj, it);
	CHECK(!vm.has_scheduled_work());
	vm.release_object(owner);
}

void cycle(const ir::Module &p_module) {
	Host host;
	vm::Interpreter vm(p_module, host);
	auto *owner = vm.construct(p_module.entry_class);
	vm::Slot it{};
	CHECK(vm.call_method(owner, "loop", nullptr, 0, &it));
	step(vm, it, false);
	vm.set_field(owner, 0, it); // Transfer the caller's only iterator reference into the back edge.
	vm.release_object(owner);
	vm.collect();
	CHECK(host.events.empty());
	CHECK(vm.has_scheduled_work());
	vm.drain_tasks();
	CHECK_EQ(host.events.size(), size_t(1));
	if (!host.events.empty()) CHECK_EQ(host.events.front(), std::string("true"));
	vm.collect();
	vm.drain_tasks();
	CHECK_EQ(host.events.size(), size_t(1));
}

} // namespace

int main() {
	const auto plain = compile(false);
	const auto owned = compile(true);
	if (check::failures()) return check::finish();
	for (const char *method : { "numbers", "items" }) {
		drop_at(plain, method, 0, false, false);
		drop_at(plain, method, 1, false, false);
		drop_at(plain, method, 1, true, false);
		drop_at(plain, method, 3, false, false);
	}
	drop_at(plain, "delayed", 1, false, false);
	drop_at(owned, "items", 1, false, true);
	immediate_pulls(plain);
	reload_cleanup(plain);
	no_cleanup(plain);
	cycle(plain);
	return check::finish();
}
