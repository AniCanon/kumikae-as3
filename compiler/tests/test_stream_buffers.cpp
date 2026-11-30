// Drive the same main-thread signal callbacks the Godot bridge uses, with a producer faster than its consumer.
#include "async_protocol.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "stream_protocol.h"

using namespace kas3;
namespace stream = ir::stream_protocol;
namespace task = ir::async_protocol;

struct Signals : vm::NoEngine, vm::Output {
	int connects = 0, drops = 0;
	void print(std::string_view) override {}
	void error(std::string_view p_text) override { errors.emplace_back(p_text); }
	std::vector<std::string> errors;
	bool stream_signal(vm::Interpreter &, vm::Object *, void *, int32_t) override { ++connects; return true; }
	void drop_signal_stream(vm::Object *) override { ++drops; }
};

vm::Object *request(vm::Interpreter &p_vm, vm::Object *p_stream, uint32_t p_slot) {
	vm::Slot input{}, result{};
	input.p = p_stream;
	CHECK(p_vm.call_function(p_vm.module().classes[p_stream->klass].methods[p_slot], &input, 1, &result));
	return static_cast<vm::Object *>(result.p);
}

int main() {
	Compilation source;
	source.add("Reader.as", R"(package {
		public class Reader {
			public function results(v:Vector.<Task.<int>>):Stream.<int> { return Task.results(v); }
		}
	})");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	uint32_t buffered = ir::NONE;
	for (uint32_t i = 0; i < module.classes.size(); ++i) if (module.classes[i].name == "$buffered:Stream.<int>") buffered = i;
	CHECK(buffered != ir::NONE);
	if (check::failures()) return check::finish();
	Signals host;
	vm::Interpreter vm(module, host);
	for (const int capacity : { 1, 6, 0 }) {
		auto *s = vm.construct(buffered);
		vm::Slot signal{};
		signal.p = &host;
		vm.set_field(s, stream::SIGNAL, signal);
		vm::own_field(s, stream::LIMIT).i = capacity;
		auto *first = request(vm, s, 0);
		CHECK_EQ(vm::own_field(first, task::STATUS).i, task::PENDING);
		vm.emit_stream(s, vm::any::integer(7));
		CHECK(vm::own_field(first, task::RESULT).b);
		CHECK_EQ(vm::own_field(s, stream::CURRENT).i, 7);
		vm.release_object(first);
		for (int i = 0; i < 17; ++i) vm.emit_stream(s, vm::any::integer(i));
		vm.end_stream(s);
		vm.emit_stream(s, vm::any::integer(99)); // A callback already in flight after disconnection.
		for (int i = capacity ? 17 - capacity : 0; i < 17; ++i) {
			auto *next = request(vm, s, 0);
			CHECK(vm::own_field(next, task::RESULT).b);
			CHECK_EQ(vm::own_field(s, stream::CURRENT).i, i);
			vm.release_object(next);
		}
		auto *last = request(vm, s, 0);
		CHECK_EQ(vm::own_field(last, task::STATUS).i, task::FULFILLED);
		CHECK(!vm::own_field(last, task::RESULT).b);
		vm.release_object(last);
		vm.release_object(request(vm, s, 1));
		vm.release_object(s);
	}
	auto *s = vm.construct(buffered);
	vm::Slot signal{};
	signal.p = &host;
	vm.set_field(s, stream::SIGNAL, signal);
	auto *first = request(vm, s, 0);
	constexpr int burst = 65539;
	for (int i = 0; i < burst; ++i) vm.emit_stream(s, vm::any::integer(i));
	CHECK_EQ(vm::own_field(s, stream::COUNT).u, uint32_t(burst - 1));
	vm.end_stream(s);
	bool ordered = true;
	for (int i = 1; i < burst && ordered; ++i) {
		auto *next = request(vm, s, 0);
		ordered = vm::own_field(next, task::RESULT).b && vm::own_field(s, stream::CURRENT).i == i;
		vm.release_object(next);
	}
	CHECK(ordered);
	vm.release_object(first);
	vm.release_object(s);
	CHECK(host.errors.empty());
	// A genuine allocation failure ends the stream and reaches its next reader.
	s = vm.construct(buffered);
	vm.set_field(s, stream::SIGNAL, signal);
	first = request(vm, s, 0);
	for (int i = 0; i < 5; ++i) vm.emit_stream(s, vm::any::integer(i));
	vm::fail_allocations(1);
	vm.emit_stream(s, vm::any::integer(5));
	vm::fail_allocations(0);
	CHECK(vm::own_field(s, stream::FAILED).b);
	CHECK_EQ(vm::own_field(s, stream::COUNT).u, 0u);
	auto *failed = request(vm, s, 0);
	CHECK_EQ(vm::own_field(failed, task::STATUS).i, task::FAILED);
	vm.release_object(failed);
	vm.release_object(first);
	vm.release_object(s);
	CHECK_EQ(host.connects, 5);
	CHECK_EQ(host.drops, 5);
	CHECK_EQ(host.errors.size(), size_t(1));
	if (!host.errors.empty()) CHECK(host.errors.front().find(vm::OUT_OF_MEMORY) != std::string::npos);
	return check::finish();
}
