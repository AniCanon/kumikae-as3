#include "async_protocol.h"
#include "builtins.h"
#include "check.h"
#include "interpreter.h"
#include "lower.h"

using namespace kas3;

struct OwnerHost : vm::NoEngine, vm::Output {
	std::vector<std::string> events;
	void print(std::string_view p_text) override { events.emplace_back(p_text); }
	void error(std::string_view p_text) override { events.emplace_back(p_text); }
};

int main() {
	Compilation source;
	source.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	source.add("Door.as", R"(package {
		import godot.Node;
		public class Door extends Node {
			public async function events(wait:Boolean):Stream.<int> {
				try {
					if (wait) await Task.delay(60);
					yield 1;
					trace("unexpected");
				} finally { trace("cleanup"); }
			}
		}
	})");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module));
	if (check::failures()) return check::finish();
	CHECK_EQ(module.classes[module.entry_class].native_base, std::string("Node"));
	OwnerHost host;
	vm::Interpreter vm(module, host);
	for (const bool pending : { false, true }) {
		auto *node = vm.construct(module.entry_class, &host);
		vm::Slot wait{}, stream{}, active{};
		wait.b = pending;
		CHECK(vm.call_method(node, "events", &wait, 1, &stream));
		auto *s = static_cast<vm::Object *>(stream.p);
		CHECK(vm.call_function(module.classes[s->klass].methods[0], &stream, 1, &active));
		auto *pull = static_cast<vm::Object *>(active.p);
		CHECK_EQ(vm::own_field(pull, ir::async_protocol::STATUS).i, pending ? ir::async_protocol::PENDING : ir::async_protocol::FULFILLED);
		host.events.clear();
		vm.cancel_owned_tasks(node);
		CHECK_EQ(host.events.size(), size_t(1));
		if (!host.events.empty()) CHECK_EQ(host.events[0], std::string("cleanup"));
		vm.cancel_owned_tasks(node);
		vm.drain_tasks();
		CHECK_EQ(host.events.size(), size_t(1));
		CHECK_EQ(vm::own_field(pull, ir::async_protocol::STATUS).i, pending ? ir::async_protocol::FAILED : ir::async_protocol::FULFILLED);
		vm.release_object(pull);
		vm.release_object(s);
		vm.release_object(node);
	}
	return check::finish();
}
