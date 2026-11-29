#include "lower_sequences.h"
#include "lower_streams.h"
#include "lower_statements.h"
#include "lower_tasks.h"

namespace kas3 {
namespace ir {

void Statements::sequence_call(uint32_t p_sequence, uint32_t p_class, uint32_t p_slot, uint32_t p_result, uint32_t p_position) {
	const uint32_t call = l_.emit(Op::CallVirtual, p_position, p_result, p_slot, l_.arguments({ p_sequence }));
	l_.fn().virtual_receivers.emplace_back(call, p_class);
}

void Statements::sequence_loop(ForIn *p_loop) {
	const uint32_t position = p_loop->offset;
	const bool signal = p_loop->awaited && l_.signal_ && p_loop->collection->type->symbol == l_.signal_;
	const Type *type = signal ? l_.compilation_.stream_type(p_loop->element) : p_loop->collection->type;
	const bool stream = type->kind == Type::Stream;
	const uint32_t base = stream ? Streams(l_).base(type) : Sequences(l_).base(type);
	const uint32_t sequence = l_.reg(Kind::Obj);
	const uint32_t source = signal ? Streams(l_).signal(p_loop->collection, nullptr, type, position) : l_.expression(p_loop->collection, Kind::Obj);
	l_.emit(Op::Move, position, sequence, source);
	const uint32_t empty = l_.emit(Op::JumpIfNot, position, l_.convert(sequence, Kind::Bool, position), 0);

	TryBlock cleanup;
	cleanup.sequence = sequence;
	cleanup.await_close = stream;
	cleanup.sequence_class = base;
	cleanup.exit_reg = l_.reg(Kind::I32);
	l_.tries_.push_back(std::move(cleanup));
	open_loop();
	const uint32_t top = l_.here();
	l_.emit(Op::Stmt, position);
	uint32_t more = l_.reg(stream ? Kind::Obj : Kind::Bool);
	sequence_call(sequence, base, Sequences::ADVANCE, more, position);
	if (stream) {
		more = Tasks(l_).wait(more, l_.compilation_.instance_type(l_.boolean_), position);
	}
	const uint32_t done = l_.emit(Op::JumpIfNot, position, more, 0);

	const uint32_t value = l_.engine_reg(l_.module_.classes[base].fields[Sequences::CURRENT].kind, type->element);
	l_.emit(Op::GetField, position, value, sequence, Sequences::CURRENT);
	if (p_loop->declaration && p_loop->declaration->declarators.count == 1) {
		const Declarator &decl = p_loop->declaration->declarators[0];
		l_.store_iteration(l_.place_of_symbol(decl.symbol, 0, decl.offset), p_loop, value);
	} else if (p_loop->target) {
		l_.store_iteration(l_.place_of(p_loop->target), p_loop, value);
	} else {
		l_.refuse(position, "this loop variable");
	}
	statement(p_loop->body);
	l_.emit(Op::Jump, position, top);
	l_.patch(done, l_.here());
	finish_loop(top);

	TryBlock block = std::move(l_.tries_.back());
	l_.tries_.pop_back();
	const uint32_t end = l_.here();
	l_.emit(Op::ConstI32, position, block.exit_reg, 0);
	block.to_finally.push_back(l_.emit(Op::Jump, position, 0));
	finally_on_error(block, top, end, position);
	l_.patch(empty, l_.here());
}

} // namespace ir
} // namespace kas3
