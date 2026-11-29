// An embedder controls task completion order and grouping. Only draining may deliver completed results.
#include "check.h"
#include "any.h"
#include "interpreter.h"
#include "lower.h"
#include "work_pool.h"

#include <thread>

using namespace kas3;

template <typename F, typename... Args>
static void on_pool_thread(F p_function, Args... p_args) {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
	p_function(p_args...);
#else
	std::thread(p_function, p_args...).join();
#endif
}

struct Pool : vm::NoEngine, vm::Output, vm::WorkPool {
	struct Job { Entry run; void *data; bool complete = false; bool joined = false; };
	std::vector<Job> tasks;
	std::vector<std::string> output;
	uint32_t groups = 0;
	bool shutting_down = false;
	vm::WorkPool *work_pool() override { return this; }
	unsigned capacity() const override { return 2; }
	std::chrono::milliseconds slice() const override { return std::chrono::hours(1); }
	Ticket submit(Entry p_entry, void *p_data) override {
		tasks.push_back({ p_entry, p_data });
		return static_cast<Ticket>(tasks.size() - 1);
	}
	bool complete(Ticket id) override { return tasks[id].complete; }
	void join(Ticket id) override {
		if (!tasks[id].complete) {
			CHECK(shutting_down);
			run(id);
		}
		CHECK(!tasks[id].joined);
		tasks[id].joined = true;
	}
	bool group(GroupEntry entry, void *data, uint32_t count) override {
		++groups;
		for (uint32_t i = 0; i < count; ++i) on_pool_thread(entry, data, i);
		return true;
	}
	void run(size_t index) { on_pool_thread(tasks[index].run, tasks[index].data); tasks[index].complete = true; }
	void print(std::string_view line) override { output.emplace_back(line); }
	void error(std::string_view line) override { output.emplace_back(line); }
};

static void check_pool() {
	Compilation source;
	source.add("Game.as", R"(package {
		import kumikae.concurrent.Parallel;
		import kumikae.concurrent.AtomicInt;
		public class Game {
			private static function number(i:int):int { return i; }
			private static function mark(gate:AtomicInt):int { return gate.add(1); }
			private async function read():void {
				var input:Vector.<Task.<int>> = new <Task.<int>>[Task.run(number, 1), Task.run(number, 2), Task.run(number, 3), Task.run(number, 4)];
				var gate:AtomicInt = new AtomicInt();
				var skipped:Task.<int> = Task.run(mark, gate);
				skipped.cancel();
				for each await (var result:int in Task.results(input)) trace(result);
				trace(gate.load());
			}
			public function Game() {
				trace(Task.workers);
				read();
				var v:Vector.<int> = new Vector.<int>(8);
				Parallel.each(8, function(i:int):void { v[i] = i + 1; });
				trace(v[7]);
			}
		}
	})");
	source.check();
	ir::Module module;
	CHECK_EQ(source.format_diagnostics(false), std::string());
	CHECK(ir::lower(source, &module));
	if (check::failures()) return;
	Pool pool;
	vm::Interpreter vm(module, pool);
	CHECK(vm.run_program());
	CHECK_EQ(pool.tasks.size(), size_t(2));
	CHECK_EQ(pool.groups, 1u);
	CHECK(pool.output == std::vector<std::string>({ "2", "8" }));
	if (check::failures()) return;
	on_pool_thread(pool.tasks[1].run, pool.tasks[1].data);
	vm.drain_workers(); // The job published its notification while the host still owns its callback.
	CHECK(!pool.tasks[1].joined);
	vm.drain_tasks();
	CHECK(pool.output == std::vector<std::string>({ "2", "8", "2", "3", "4" }));
	pool.tasks[1].complete = true;
	pool.run(0);
	CHECK_EQ(pool.output.size(), size_t(5));
	vm.drain_workers();
	vm.drain_tasks();
	CHECK(pool.output == std::vector<std::string>({ "2", "8", "2", "3", "4", "1", "0" }));
	CHECK_EQ(pool.tasks.size(), size_t(2)); // A lane claimed the backlog without waiting for another game frame.
	pool.shutting_down = true;
	CHECK(pool.tasks[0].joined && pool.tasks[1].joined);
	Pool stopping;
	vm::Interpreter reloading(module, stopping);
	CHECK(reloading.run_program());
	stopping.shutting_down = true;
	reloading.cancel_jobs_for_reload(); // Reap queued callbacks before the code they refer to can be replaced.
	CHECK(stopping.tasks[0].joined && stopping.tasks[1].joined);
	CHECK(!reloading.has_jobs());
}

static void tagged_pointer_reaches_another_thread() {
#if !defined(__ANDROID__)
	if constexpr (sizeof(uintptr_t) == 8 && vm::any::HEAP_TAGGED) {
		// Android uses a process-wide heap tag. No test pointer is dereferenced.
		auto *pointer = reinterpret_cast<vm::Object *>(static_cast<uintptr_t>(UINT64_C(0xab00000000000100)));
		vm::Slot packed;
		on_pool_thread([&] { packed = vm::any::object(pointer); });
		on_pool_thread([&] { CHECK_EQ(vm::any::pointer(packed), pointer); });
	}
#endif
}

int main() {
	const auto strings_before = vm::live_strings();
	const auto objects_before = vm::live_objects();
	check_pool();
	tagged_pointer_reaches_another_thread();
	CHECK_EQ(vm::live_strings(), strings_before);
	CHECK_EQ(vm::live_objects(), objects_before);
	return check::finish();
}
