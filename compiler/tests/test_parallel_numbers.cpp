// Same-index captures may alias. A short vector or a subscript other than the lane's index must fall
// back before any stores, so the ordinary bytecode raises its range error at the source instruction.
#include "check.h"
#include "parallel_numbers.h"

#include <array>

using namespace kas3;

int main() {
	using ir::Kind;
	using ir::Op;
	ir::Module m;
	m.classes.resize(2);
	m.classes[0].fields = { { "$outer", Kind::Obj }, { "a", Kind::Obj, 1 }, { "b", Kind::Obj, 1 }, { "factor", Kind::F64 } };
	m.classes[1].element = Kind::F64;
	ir::Function f;
	f.parameters = 2;
	f.registers = { Kind::Obj, Kind::I32, Kind::Obj, Kind::F64, Kind::F64, Kind::F64, Kind::Obj, Kind::F64 };
	f.code = { { Op::GetField, 2, 0, 1 }, { Op::VecGet, 3, 2, 1 }, { Op::GetField, 4, 0, 3 },
		{ Op::MulF64, 5, 3, 4 }, { Op::VecSet, 2, 1, 5 }, { Op::GetField, 6, 0, 2 },
		{ Op::VecGet, 7, 6, 1 }, { Op::AddF64, 5, 5, 7 }, { Op::VecSet, 6, 1, 5 }, { Op::ReturnVoid } };
	std::array<vm::Slot, 130> slots{};
	for (size_t i = 0; i < slots.size(); ++i) slots[i].d = static_cast<double>(i);
	vm::ParallelCapture capture;
	capture.klass = 0;
	capture.fields.resize(4);
	for (const auto index : { 1, 2 }) {
		capture.fields[index].klass = 1;
		capture.fields[index].places = slots.data();
		capture.fields[index].length = slots.size();
	}
	capture.fields[3].scalar.d = 1.5;
	auto program = vm::ParallelNumbers::prepare(m, f, capture, slots.size());
	CHECK(program.has_value());
	if (program) program->run(3, slots.size() - 1);
	for (size_t i = 0; i < slots.size(); ++i) CHECK_EQ(slots[i].d, (i < 3 || i == slots.size() - 1) ? double(i) : 3.0 * i);
	capture.fields[2].length--;
	CHECK(!vm::ParallelNumbers::prepare(m, f, capture, slots.size()));
	capture.fields[2].length++;
	f.code.insert(f.code.begin(), { Op::ConstI32, 1, 0 });
	CHECK(!vm::ParallelNumbers::prepare(m, f, capture, slots.size()));
	f.code[0] = { Op::I32ToF64, 7, 1 };
	f.code[2].c = 7;
	CHECK(!vm::ParallelNumbers::prepare(m, f, capture, slots.size()));
	f.code[2].c = 1;
	f.code[0] = { Op::Jump, 1 };
	CHECK(!vm::ParallelNumbers::prepare(m, f, capture, slots.size()));
	return check::finish();
}
