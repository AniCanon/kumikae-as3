#include "check.h"
#include "lower.h"
#include "reload.h"

#include <chrono>
#include <thread>

using namespace kas3;
namespace {
struct Output : vm::Output {
	std::vector<std::string> replies;
	std::vector<std::string> errors;
	void print(std::string_view line) override { replies.emplace_back(line); }
	void error(std::string_view line) override { errors.emplace_back(line); }
};

ir::Module program(int factor, bool rename_reply = false, bool remove_state = false, size_t p_line_offset = 0) {
	Compilation compilation;
	const std::string code = R"(package {
		import kumikae.concurrent.Worker;
		public class Game {
			private var worker:Worker.<int,int>;
			public function open():void { worker = new Worker.<int,int>(Counter, reply, failed); }
			public function post(n:int):uint { return worker.post(n); }
			public function close():void { worker.close(); }
			private function reply(id:uint, n:int):void { trace("v", FACTOR, id, n); }
			private function failed(id:uint, error:String):void { trace("error", id, error); }
		}
	}
	interface Counts { function onMessage(n:int):int; }
	class Counter implements Counts {
		private var total:int = 10;
		private var saved:*;
		public function onMessage(n:int):int {
			if (n == 10) saved = new Extra();
			if (n < 0) throw new Error("negative");
			return total += n * FACTOR;
		}
	} class Extra {})";
	std::string source = code;
	for (size_t at; (at = source.find("FACTOR")) != std::string::npos;) source.replace(at, 6, std::to_string(factor));
	if (remove_state) {
		source.replace(source.find("new Extra()"), 11, "null");
		source.erase(source.find("class Extra {}"), 14);
	}
	if (rename_reply) {
		for (size_t at; (at = source.find("reply")) != std::string::npos;) source.replace(at, 5, "changed");
	}
	compilation.add("Game.as", std::string(p_line_offset, '\n') + source);
	compilation.check();
	CHECK_EQ(compilation.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(compilation, &module));
	return module;
}

bool post(vm::Interpreter &vm, vm::Object *game, int n, uint32_t id) {
	vm::Slot slot{}, result{};
	slot.i = n;
	const bool sent = vm.call_method(game, "post", &slot, 1, &result);
	CHECK(sent && result.u == id);
	return sent;
}

void finish(vm::Interpreter &vm, vm::Object *game) {
	CHECK(vm.call_method(game, "close", nullptr, 0, nullptr));
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
	while (vm.has_open_mailboxes() && std::chrono::steady_clock::now() < until) {
		vm.drain_workers();
		std::this_thread::yield();
	}
	CHECK(!vm.has_open_mailboxes());
}

void edit_running_worker() {
	auto first = program(1), second = program(2, false, false, 4);
	Output output;
	vm::Interpreter old(first, output), fresh(second, output);
	old.set_statement_hook([](vm::Interpreter &, void *) { return true; }, nullptr);
	auto *game = old.construct(first.entry_class);
	CHECK(old.call_method(game, "open", nullptr, 0, nullptr));
	post(old, game, 2, 1);
	post(old, game, -1, 2);
	vm::Reload edit(old, fresh);
	auto *moved = edit.object(game);
	CHECK(edit.tasks());
	edit.commit_task_waits();
	CHECK(!old.has_open_mailboxes() && fresh.has_open_mailboxes());
	if (post(fresh, moved, 3, 3)) {
		finish(fresh, moved);
		CHECK_EQ(output.replies.size(), size_t(3));
		if (output.replies.size() == 3) {
			CHECK_EQ(output.replies[0], std::string("v 2 1 12"));
			CHECK(output.replies[1].find("error 2 Error: negative") == 0);
			CHECK(output.replies[1].find("submitted at Game/post()[Game.as:6]") != std::string::npos);
			CHECK_EQ(output.replies[2], std::string("v 2 3 18"));
		}
	}
	CHECK(output.errors.empty());
	fresh.release_object(moved);
	old.release_object(game);
}
void rollback_and_repeat() {
	auto first = program(1), invalid = program(2, true), second = program(2), third = program(3);
	Output output;
	vm::Interpreter a(first, output), b(second, output), c(third, output);
	auto *start = a.construct(first.entry_class);
	CHECK(a.call_method(start, "open", nullptr, 0, nullptr));
	{
		vm::Interpreter bad(invalid, output);
		vm::Reload rejected(a, bad);
		CHECK(!rejected.tasks());
		CHECK(!rejected.worker_error().empty());
	}
	CHECK(a.has_open_mailboxes());
	post(a, start, 1, 1);
	vm::Reload edit(a, b);
	auto *middle = edit.object(start);
	CHECK(edit.tasks());
	edit.commit_task_waits();
	post(b, middle, 2, 2);
	vm::Reload again(b, c);
	auto *latest = again.object(middle);
	CHECK(again.tasks());
	again.commit_task_waits();
	post(c, latest, 3, 3);
	finish(c, latest);
	CHECK((output.replies == std::vector<std::string>{ "v 3 1 11", "v 3 2 15", "v 3 3 24" }));
	CHECK(output.errors.empty());
	c.release_object(latest);
	b.release_object(middle);
	a.release_object(start);
}
void failed_worker_migration_recovers() {
	auto first = program(1), missing = program(2, false, true), restored = program(3);
	Output output;
	vm::Interpreter a(first, output), b(missing, output), c(restored, output);
	auto *start = a.construct(first.entry_class);
	CHECK(a.call_method(start, "open", nullptr, 0, nullptr));
	post(a, start, 10, 1); // The isolated handler's field now reaches Extra.
	vm::Reload edit(a, b);
	auto *middle = edit.object(start);
	CHECK(edit.tasks());
	edit.commit_task_waits();
	post(b, middle, 1, 2);
	vm::Reload again(b, c);
	auto *latest = again.object(middle);
	CHECK(again.tasks());
	again.commit_task_waits();
	post(c, latest, 2, 3);
	finish(c, latest);
	CHECK_EQ(output.replies.size(), size_t(3));
	if (output.replies.size() == 3) {
		CHECK_EQ(output.replies[0], std::string("v 3 1 20"));
		CHECK(output.replies[1].find("error 2 Cannot reload the worker: its live state needs Extra") == 0);
		CHECK_EQ(output.replies[2], std::string("v 3 3 26"));
	}
	CHECK(output.errors.empty());
	c.release_object(latest);
	b.release_object(middle);
	a.release_object(start);
}
} // namespace
int main() {
	const auto objects = vm::live_objects();
	edit_running_worker();
	rollback_and_repeat();
	failed_worker_migration_recovers();
	CHECK_EQ(vm::live_objects(), objects);
	return check::finish();
}
