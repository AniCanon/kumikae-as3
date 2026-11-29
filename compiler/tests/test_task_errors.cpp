#include "check.h"
#include "interpreter.h"
#include "lower.h"

using namespace kas3;

struct Log final : vm::Output {
	std::vector<std::string> errors;
	std::string source;
	int32_t line = 0;
	void error_at(std::string_view text, std::string_view, std::string_view file, int32_t at) override {
		source = file;
		line = at;
		error(text);
	}
	void print(std::string_view) override {}
	void error(std::string_view p_text) override { errors.emplace_back(p_text); }
};

static void stream_throw_site() {
	Compilation source;
	source.add("Producer.as", R"(package {
		public class Producer {
			public async function items():Stream.<int> {
				yield 1;
				throw "unobserved stream failure";
			}
		}
	})");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	Log log;
	vm::Interpreter vm(module, log);
	auto *owner = vm.construct(module.entry_class);
	vm::Slot stream{};
	CHECK(vm.call_method(owner, "items", nullptr, 0, &stream));
	const auto advance = module.classes[static_cast<vm::Object *>(stream.p)->klass].methods[0];
	for (int i = 0; i < 2; ++i) {
		vm::Slot pull{};
		CHECK(vm.call_function(advance, &stream, 1, &pull));
		vm.discard(ir::Kind::Obj, pull);
	}
	vm.discard(ir::Kind::Obj, stream);
	vm.release_object(owner);
	CHECK_EQ(log.errors.size(), size_t(1));
	CHECK_EQ(log.line, 5);
	CHECK_EQ(log.source, std::string("Producer.as"));
}

static void awaited_stream_throw_site() {
	Compilation source;
	std::string text;
	CHECK(read_file(std::string(KAS3_TESTS_DIR) + "/run/Primitive.as", &text));
	source.add("Primitive.as", text);
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	Log log;
	{
		vm::Interpreter vm(module, log);
		CHECK(vm.run_program());
		vm.finish_standalone_tasks();
	}
	CHECK_EQ(log.errors.size(), size_t(1));
	CHECK_EQ(log.source, std::string("Primitive.as"));
	CHECK_EQ(log.line, 6);
	if (!log.errors.empty()) {
		CHECK(log.errors[0].find("at Primitive/values()[Primitive.as:6]") != std::string::npos);
		CHECK(log.errors[0].find("Primitive.as:4]") == std::string::npos);
		CHECK(log.errors[0].find("awaited at Primitive/consume()[Primitive.as:9]") != std::string::npos);
	}
}

int main() {
	stream_throw_site();
	awaited_stream_throw_site();
	Compilation source;
	source.add("Trap.as", R"(package {
		public class Trap {
			private async function fail():void {
				await Task.delay(0);
				throw new Error("unobserved failure");
			}
			private async function recover():void {
				try { await fail(); } catch (e:Error) {}
			}
			public function Trap() { recover(); fail(); }
		}
	})");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	Log log;
	{
		vm::Interpreter vm(module, log);
		CHECK(vm.run_program());
		vm.finish_standalone_tasks();
	}
	CHECK_EQ(log.errors.size(), size_t(1));
	CHECK_EQ(log.source, std::string("Trap.as"));
	CHECK_EQ(log.line, 5);
	if (!log.errors.empty()) {
		CHECK(log.errors[0].find("unobserved failure") != std::string::npos);
		CHECK(log.errors[0].find("Trap/fail()") != std::string::npos);
		CHECK(log.errors[0].find("Trap.as:5") != std::string::npos);
	}
	return check::finish();
}
