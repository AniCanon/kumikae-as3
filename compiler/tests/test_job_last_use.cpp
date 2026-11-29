// An ordinary compiled AS3 call can move its private buffer. A later read, external owner or debugger keeps a snapshot.
#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"

#include <chrono>
#include <thread>

using namespace kas3;

struct Observe final : vm::Output {
	vm::Interpreter *owner = nullptr;
	void *places = nullptr;
	void print(std::string_view line) override {
		if (line != "observe") return;
		vm::Slot local;
		ir::Kind kind;
		for (size_t frame = owner->depth(); frame-- > 0;) {
			if (owner->local_at(frame, "data", &local, &kind) && kind == ir::Kind::Obj) {
				places = static_cast<vm::Vector *>(local.p)->places; // Observe the address without retaining or changing the vector.
				return;
			}
		}
	}
	void error(std::string_view error) override { vm::StandaloneOutput{}.error(error); }
};

void check_job(Observe &p_host, const ir::Module &p_module, const char *p_name, bool p_moves) {
	p_host.places = nullptr;
	uint32_t fn = ir::NONE;
	for (uint32_t i = 0; i < p_module.functions.size(); ++i) if (p_module.functions[i].name == p_name) fn = i;
	CHECK(fn != ir::NONE);
	vm::Slot result;
	result.bits = 0;
	CHECK(p_host.owner->call_function(fn, nullptr, 0, &result));
	auto *task = static_cast<vm::Object *>(result.p);
	CHECK(task && p_host.places);
	if (!task) return;
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (vm::own_field(task, ir::async_protocol::STATUS).i == ir::async_protocol::PENDING && std::chrono::steady_clock::now() < until) {
		p_host.owner->drain_workers();
		std::this_thread::yield();
	}
	CHECK(vm::own_field(task, ir::async_protocol::STATUS).i == ir::async_protocol::FULFILLED);
	auto *vector = static_cast<vm::Vector *>(vm::own_field(task, ir::async_protocol::RESULT).p);
	CHECK(vector && vector->length == 4096);
	if (vector) CHECK_EQ(vector->places == p_host.places, p_moves);
	p_host.owner->release_object(task);
}

int main() {
	Compilation source;
	source.add("Input.as", "package { public class Input {"
			" private static var escaped:Vector.<Number>;"
			" public static function echo(data:Vector.<Number>):Vector.<Number> { return data; }"
			" public static function second(a:Vector.<Number>, b:Vector.<Number>):Vector.<Number> { return b; }"
			" public static function moveSecond():Task.<Vector.<Number>> { var shared:Vector.<Number>=new Vector.<Number>(4096);"
			" var data:Vector.<Number>=new Vector.<Number>(4096); escaped=shared; trace('observe'); return Task.run(second, shared, data); }"
			" public static function move():Task.<Vector.<Number>> { var data:Vector.<Number>=new Vector.<Number>(4096);"
			" trace('observe'); return Task.run(echo, data); }"
			" public static function keep():Task.<Vector.<Number>> { var data:Vector.<Number>=new Vector.<Number>(4096);"
			" trace('observe'); var t:Task.<Vector.<Number>> = Task.run(echo, data); escaped=data; data[0]=17; return t; }"
			" public static function alias():Task.<Vector.<Number>> { var data:Vector.<Number>=new Vector.<Number>(4096);"
			" trace('observe'); escaped=data; return Task.run(echo, data); } } }");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	if (check::failures()) return check::finish();
	Observe host;
	vm::Interpreter owner(module, host);
	host.owner = &owner;
	CHECK(owner.start());
	check_job(host, module, "Input/move", true);
	check_job(host, module, "Input/moveSecond", true);
	check_job(host, module, "Input/keep", false);
	check_job(host, module, "Input/alias", false);
	return check::finish();
}
