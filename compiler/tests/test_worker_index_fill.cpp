// Recognize a complete side-effect-free numeric initialization; preserve ordinary execution otherwise.
#include "check.h"
#include "fields.h"
#include "counted_loops.h"
#include "lower.h"

using namespace kas3;

int main() {
	Compilation source;
	source.add("Fills.as", R"AS(package { public class Fills {
		public static function numbers(v:Vector.<Number>):void { for (var i:int=0; i<v.length; ++i) v[i]=i; }
		public static function bytes(v:Vector.<byte>):void { for (var i:int=0; i<v.length; ++i) v[i]=byte(i); }
		public static function floats(v:Vector.<float>):void { for (var i:int=0; i<v.length; ++i) v[i]=i; }
		public static function ints(v:Vector.<int>, item:int):void { for (var i:int=0; i<v.length; ++i) v[i]=item; }
		public static function other(v:Vector.<int>, w:Vector.<int>):void { for (var i:int=0; i<v.length; ++i) w[i]=i; }
		public static function shifted(v:Vector.<int>):void { for (var i:int=0; i<v.length; ++i) v[i+1]=i; }
		public static function effects(v:Vector.<int>):void { for (var i:int=0; i<v.length; ++i) { v[i]=i; trace(i); } }
	} })AS");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	vm::CountedLoops loops(module);
	for (uint32_t f = 0; f < module.functions.size(); ++f) {
		const auto &fn = module.functions[f];
		if (fn.name.rfind("Fills/", 0) != 0) continue;
		bool recognized = false;
		for (uint32_t pc = 0; pc < fn.code.size(); ++pc) {
			const auto *step = loops.at(f, pc);
			if (!step) continue;
			recognized = true;
			if (fn.name != "Fills/numbers") continue;
			const auto klass = fn.parameter_classes[0];
			auto *v = vm::new_vector_of(module.classes[klass], klass, 64, true, nullptr);
			std::vector<vm::Slot> registers(fn.registers.size());
			registers[step->bound].p = v;
			registers[step->counter].i = 0;
			uint32_t budget = 41;
			CHECK_EQ(step->advance(registers.data(), module, false, budget), ir::NONE);
			CHECK_EQ(budget, 41u);
			CHECK_EQ(step->advance(registers.data(), module, true, budget), step->body);
			CHECK_EQ(budget, 1u);
			CHECK_EQ(registers[step->counter].i, 21);
			CHECK_EQ(vm::place(v, 20).d, 20.0);
			CHECK_EQ(vm::place(v, 21).d, 0.0);
			vm::free_vector(v);
		}
		CHECK_EQ(recognized, fn.name == "Fills/numbers" || fn.name == "Fills/bytes" ||
				fn.name == "Fills/floats" || fn.name == "Fills/ints");
	}
	return check::finish();
}
