#include "index_fill.h"

#include <algorithm>

namespace kas3::vm {

std::optional<IndexFill> IndexFill::match(const ir::Function &fn, const ir::AdjacentUses &uses,
		uint32_t head, uint32_t increment, uint32_t index) {
	using ir::Op;
	const auto *code = fn.code.data() + head;
	const uint32_t length = increment - head;
	if (length < 8 || length > 10 || code[0].op != Op::Stmt || code[1].op != Op::I32ToF64 || code[1].b != index ||
			code[2].op != Op::VecLength || code[3].op != Op::U32ToF64 || code[3].b != code[2].a ||
			code[4].op != Op::LtF64 || code[4].b != code[1].a || code[4].c != code[3].a ||
			code[5].op != Op::JumpIfNot || code[5].a != code[4].a || code[6].op != Op::Stmt) return {};
	for (uint32_t i = 1; i <= 4; ++i) {
		if (!uses.only_consumer(code[i].a, head + i + 1)) return {};
	}
	const auto &store = code[length - 1];
	if (store.op != Op::VecSet || store.a != code[2].b || store.b != index || fn.registers[index] != ir::Kind::I32 ||
			fn.registers[store.a] != ir::Kind::Obj) return {};
	const auto kind = fn.registers[store.c];
	if (kind != ir::Kind::I32 && kind != ir::Kind::U32 && kind != ir::Kind::U8 && !ir::is_floating(kind)) return {};
	if (length == 8) return IndexFill{ kind, store.c == index ? ir::NONE : store.c };
	const auto &first = code[7];
	if (!uses.only_consumer(first.a, head + 8)) return {};
	if (length == 9 && first.a == store.c) {
		if (first.op == Op::ConstI32 || first.op == Op::ConstU32 || first.op == Op::ConstF64) return IndexFill{ kind, store.c };
		if (first.b == index && ((first.op == Op::I32ToF64 && kind == ir::Kind::F64) ||
				(first.op == Op::I32ToU32 && kind == ir::Kind::U32) || (first.op == Op::I32ToU8 && kind == ir::Kind::U8))) return IndexFill{ kind };
	}
	if (length == 10 && kind == ir::Kind::F32 && first.op == Op::I32ToF64 && first.b == index && code[8].op == Op::F64ToF32 &&
			code[8].b == first.a && code[8].a == store.c && uses.only_consumer(store.c, head + 9)) return IndexFill{ kind };
	return {};
}

uint32_t IndexFill::advance(const ir::Module &module, Slot *values, uint32_t vector_reg, uint32_t counter,
		uint32_t head, uint32_t &countdown) const {
	auto *vector = static_cast<Vector *>(values[vector_reg].p);
	const int32_t current = values[counter].i;
	if (!vector || vector->klass >= module.classes.size() || module.classes[vector->klass].element != kind ||
			current < 0 || static_cast<uint32_t>(current) >= vector->length) return ir::NONE;
	const uint32_t first = static_cast<uint32_t>(current) + 1;
	// Leave at least one ordinary iteration to establish all temporary registers before normal exit.
	if (first >= vector->length) return ir::NONE;
	const uint32_t count = std::min(vector->length - first - 1, (countdown - 1) / 2);
	if (count < 8) return ir::NONE;
	const uint32_t end = first + count;
	const Slot item = scalar == ir::NONE ? Slot{} : values[scalar];
	const auto fill = [&](auto write, auto repeated) {
		if (scalar == ir::NONE) {
			for (uint32_t i = first; i < end; ++i) write(i, i);
		} else {
			for (uint32_t i = first; i < end; ++i) write(i, repeated);
		}
	};
	switch (kind) {
		case ir::Kind::F64: fill([&](uint32_t i, double v) { slots_of(vector)[i].d = v; }, item.d); break;
		case ir::Kind::F32: fill([&](uint32_t i, float v) { floats_of(vector)[i] = v; }, static_cast<float>(item.d)); break;
		case ir::Kind::U8: fill([&](uint32_t i, uint8_t v) { bytes_of(vector)[i] = v; }, static_cast<uint8_t>(item.u)); break;
		default: fill([&](uint32_t i, int32_t v) { numbers_of(vector)[i] = v; }, item.i); break;
	}
	values[counter].i = static_cast<int32_t>(end);
	countdown -= count * 2;
	return head;
}

} // namespace kas3::vm
