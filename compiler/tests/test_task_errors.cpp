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

int main() {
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
