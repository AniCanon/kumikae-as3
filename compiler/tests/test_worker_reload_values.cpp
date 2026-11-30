// The first message stays inside the old handler until the owner has already committed a new build.
#include "check.h"
#include "lower.h"
#include "reload.h"

#include <chrono>
#include <thread>

using namespace kas3;
namespace {
struct Output : vm::Output {
	std::vector<std::string> lines;
	void print(std::string_view text) override { lines.emplace_back(text); }
	void error(std::string_view text) override { lines.emplace_back(text); }
};

ir::Module program(bool edited) {
	Compilation source;
	std::string code = R"(package {
		import kumikae.concurrent.*;
		public class Owner {
			private var w:Worker.<Packet,Packet>;
			private var gate:AtomicInt = new AtomicInt();
			public function open():void { w = new Worker.<Packet,Packet>(Handler, reply, failed); }
			public function post():uint { var p:Packet = new Packet(); p.gate = gate; return w.post(p); }
			public function ring():void { gate.store(2); }
			public function waiting():Boolean { return gate.load() == 1; }
			public function close():void { w.close(); }
			private function reply(id:uint, p:Packet):void { trace(id, p.n, p.self === p, p.gate.load()); }
			private function failed(id:uint, e:String):void { trace(id, e); }
		}
	}
	import kumikae.concurrent.AtomicInt;
	class Packet { FIELDS public var self:Packet; }
	interface Handles { function onMessage(p:Packet):Packet; }
	class Handler implements Handles {
		private var old:Packet;
		public function onMessage(p:Packet):Packet {
			if (!old) {
				p.gate.store(1);
				while (p.gate.load() == 1) {}
				p.n = 7;
			} else { p.n = old.n + ADD; }
			p.self = p;
			old = p;
			return p;
		}
	})";
	code.replace(code.find("FIELDS"), 6, edited ? "public var extra:String; public var n:int; public var gate:AtomicInt;" :
			"public var gate:AtomicInt; public var n:int;");
	code.replace(code.find("ADD"), 3, edited ? "6" : "1");
	source.add("Owner.as", code);
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module mod;
	CHECK(ir::lower(source, &mod));
	return mod;
}
}

int main() {
	auto old = program(false), edited = program(true);
	if (check::failures()) return check::finish();
	Output output;
	{
		vm::Interpreter before(old, output), after(edited, output);
		before.set_time_limit(4000);
		auto *owner = before.construct(old.entry_class);
		CHECK(before.call_method(owner, "open", nullptr, 0, nullptr));
		vm::Slot value{};
		CHECK(before.call_method(owner, "post", nullptr, 0, &value) && value.u == 1);
		auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		while (std::chrono::steady_clock::now() < until) {
			before.call_method(owner, "waiting", nullptr, 0, &value);
			if (value.b) break;
			std::this_thread::yield();
		}
		CHECK(value.b);
		vm::Reload reload(before, after);
		auto *moved = reload.object(owner);
		CHECK(reload.tasks());
		reload.commit_task_waits();
		CHECK(after.call_method(moved, "post", nullptr, 0, &value) && value.u == 2);
		CHECK(after.call_method(moved, "ring", nullptr, 0, nullptr));
		CHECK(after.call_method(moved, "close", nullptr, 0, nullptr));
		until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		while (after.has_open_mailboxes() && std::chrono::steady_clock::now() < until) {
			after.drain_workers();
			std::this_thread::yield();
		}
		CHECK(!after.has_open_mailboxes());
		CHECK((output.lines == std::vector<std::string>{ "1 7 true 2", "2 13 true 2" }));
		after.release_object(moved);
		before.release_object(owner);
	}
	CHECK_EQ(vm::live_objects(), size_t(0));
	return check::finish();
}
