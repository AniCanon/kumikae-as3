#include "builtins.h"
#include "check.h"
#include "ir_binary.h"
#include "interpreter.h"
#include "async_protocol.h"
#include "reload.h"
#include "lower.h"

using namespace kas3;

namespace {
struct Host : vm::NoEngine, vm::Output {
	vm::Object *listener = nullptr;
	unsigned disconnected = 0, rebound = 0;
	bool await_frame_signal(vm::Interpreter &, vm::Object *p_frame, void *, uint32_t) override {
		CHECK(!listener);
		listener = p_frame;
		return true;
	}
	void drop_signal_wait(vm::Object *p_frame) override {
		CHECK(p_frame == listener);
		listener = nullptr;
		++disconnected;
	}
	void move_signal_wait(vm::Object *p_old, vm::Interpreter &, vm::Object *p_new) override {
		CHECK(listener == p_old);
		listener = p_new;
		++rebound;
	}
	void print(std::string_view) override {}
	void error(std::string_view) override {}
};
ir::Module watcher(int p_add) {
	Compilation source;
	source.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	source.add("Watcher.as", "package { import godot.Signal; public class Watcher {"
			" public async function observe(s:Signal):int { try { return int(await s) + " + std::to_string(p_add) +
			"; } catch(e:Cancelled) { return -7; } } } }");
	source.check();
	ir::Module module;
	CHECK_EQ(source.format_diagnostics(false), std::string());
	CHECK(ir::lower(source, &module));
	return module;
}
void migrate(bool p_edit, bool p_cancel) {
	const auto old = watcher(1), next = watcher(p_edit ? 2 : 1);
	Host host;
	vm::Interpreter before(old, host), after(next, host);
	auto *watcher = before.construct(old.entry_class);
	vm::Slot signal{}, result{};
	signal.p = &host;
	CHECK(before.call_method(watcher, "observe", &signal, 1, &result));
	auto *frame = static_cast<vm::Object *>(result.p);
	CHECK(frame && host.listener == frame);
	CHECK(!frame->gc_next);
	before.collect();
	CHECK(host.listener == frame);
	vm::Reload reload(before, after);
	auto *moved = reload.object(frame);
	CHECK(moved && reload.tasks());
	if (moved) {
		reload.commit_task_waits();
		if (p_edit) {
			CHECK(!host.listener && host.disconnected == 1 && host.rebound == 0);
			CHECK_EQ(vm::own_field(moved, ir::async_protocol::STATUS).i, ir::async_protocol::FAILED);
		} else {
			CHECK(host.listener == moved && host.rebound == 1);
			CHECK(!moved->gc_next);
			if (p_cancel) {
				after.cancel_task(moved);
				after.drain_tasks();
				CHECK(!host.listener && host.disconnected == 1);
			} else {
				host.listener = nullptr; // The host consumed its one-shot listener.
				after.deliver_frame_signal(moved, false, vm::any::number(40));
				after.resume_tasks();
			}
			CHECK(moved->gc_next != nullptr);
			CHECK_EQ(vm::own_field(moved, ir::async_protocol::RESULT).i, p_cancel ? -7 : 41);
		}
		after.release_object(moved);
	}
	before.release_object(frame);
	before.release_object(watcher);
}
} // namespace

int main() {
	migrate(false, false);
	migrate(false, true);
	migrate(true, false);
	Compilation source;
	source.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	source.add("Probe.as", R"AS(package {
		import godot.*;
		public class Probe extends Node {
			public async function wait():int {
				var child:Node = await childEnteredTree;
				await treeEntered;
				return child.getChildCount();
			}
		}
	})AS");
	source.check();
	CHECK_EQ(source.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(source, &module, ir::LowerMode::Library));
	size_t registrations = 0, reads = 0, child_tasks = 0;
	for (const auto &fn : module.functions) {
		if (fn.name.find("$task:Probe/wait#") != 0) continue;
		for (const auto &in : fn.code) {
			const std::string name = ir::op_name(in.op);
			registrations += name == "TaskSignalWait";
			reads += name == "TaskSignalRead";
			child_tasks += in.op == ir::Op::New && module.classes[in.b].name.find("Task") == 0;
		}
	}
	CHECK_EQ(registrations, size_t(2));
	CHECK_EQ(reads, size_t(2));
	CHECK_EQ(child_tasks, size_t(0));
	const auto bytes = ir::write_binary(module);
	ir::Module read;
	CHECK(!ir::read_binary(bytes.data(), bytes.size(), &read));
	Compilation called;
	called.add(GODOT_DECLARATIONS_PATH, godot_declarations(), true);
	called.add("Door.as", R"(package { import godot.Node; public class Door extends Node {
		public async function wait():void { await ready(); }
	} })");
	called.check();
	CHECK(called.format_diagnostics(false).find("await the signal directly or use emit() to emit it") != std::string::npos);
	return check::finish();
}
