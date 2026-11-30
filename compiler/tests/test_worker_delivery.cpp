// Predictable queued transports make a single frame's reply budget and failed-lane replacement observable.
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "worker_values.h"

#include <deque>

using namespace kas3;

#ifndef __EMSCRIPTEN__
namespace {
int opened_jobs = 0;
class Transport final : public vm::WorkerTransport {
	const ir::Module &module_;
	bool job_, dead_, closed_ = false;
	std::deque<vm::WorkerReply> replies_;
public:
	Transport(const ir::Module &module, bool job) : module_(module), job_(job), dead_(job && ++opened_jobs == 1) {}
	bool post(uint32_t id, vm::WorkerBytes input) override {
		if (closed_) return false;
		vm::WorkerReply reply{ id, std::move(input), {} };
		if (dead_) {
			reply.error = "worker died";
			closed_ = true;
		} else if (job_) {
			vm::Slot value{};
			value.i = 21;
			vm::write_worker_value(module_, ir::Kind::I32, value, reply.value);
		}
		replies_.push_back(std::move(reply));
		return true;
	}
	bool poll(vm::WorkerReply &reply) override {
		if (replies_.empty()) return false;
		reply = std::move(replies_.front());
		replies_.pop_front();
		return true;
	}
	void reload(vm::WorkerImage, uint32_t) override {}
	void interrupt() override { close(); }
	void close() override { closed_ = true; }
	bool finished() override { return closed_ && replies_.empty(); }
};
}

namespace kas3::vm {
unsigned worker_capacity() { return 1; }
std::unique_ptr<WorkerTransport> open_worker_transport(const ir::Module &module, uint32_t handler, uint32_t, WorkerCode, WorkerImage) {
	return std::make_unique<Transport>(module, handler == ir::NONE);
}
}
#endif

int main() {
#ifndef __EMSCRIPTEN__
	Compilation compilation;
	compilation.add("Game.as", R"(package {
		import kumikae.concurrent.Worker;
		public class Game {
			private var first:int, second:int, result:int;
			public function flood():void {
				var a:Worker.<int,int> = new Worker.<int,int>(Echo, one, failure);
				var b:Worker.<int,int> = new Worker.<int,int>(Echo, two, failure);
				for (var i:int = 0; i < 96; ++i) { a.post(i); b.post(i); }
				a.close(); b.close();
			}
			private function one(id:uint, n:int):void { first++; }
			private function two(id:uint, n:int):void { second++; }
			private function failure(id:uint, s:String):void { result = -1; }
			public function counts():int { return first * 1000 + second; }
			public function answer():int { return result; }
			public async function jobs():void {
				try { await Task.run(work); } catch (firstError:Error) { result = 1; }
				try { result += await Task.run(work); } catch (nextError:Error) { result = -2; }
			}
			private static function work():int { return 21; }
		}
	}
	interface Handler { function onMessage(i:int):int; }
	class Echo implements Handler { public function onMessage(i:int):int { return i; } })");
	compilation.check();
	CHECK_EQ(compilation.format_diagnostics(false), std::string());
	ir::Module module;
	CHECK(ir::lower(compilation, &module));
	if (check::failures()) return check::finish();
	vm::StandaloneOutput out;
	vm::Interpreter vm(module, out);
	auto *game = vm.construct(module.entry_class);
	CHECK(vm.call_method(game, "flood", nullptr, 0, nullptr));
	for (int frame = 1; frame <= 3; ++frame) {
		vm.drain_workers();
		vm::Slot result{};
		CHECK(vm.call_method(game, "counts", nullptr, 0, &result));
		CHECK_EQ(result.i, frame * 32032);
	}
	vm::Slot task{};
	CHECK(vm.call_method(game, "jobs", nullptr, 0, &task));
	for (int i = 0; i < 8; ++i) { vm.drain_workers(); vm.drain_tasks(1.0); }
	vm::Slot result{};
	CHECK(vm.call_method(game, "answer", nullptr, 0, &result));
	CHECK_EQ(result.i, 22);
	vm.release_object(static_cast<vm::Object *>(task.p));
	vm.release_object(game);
#endif
	return check::finish();
}

