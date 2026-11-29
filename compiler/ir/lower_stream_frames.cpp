#include "lower_stream_frames.h"

#include "async_protocol.h"
#include "lower_frame_code.h"
#include "lower_streams.h"
#include "lower_task_frames.h"

namespace kas3 {
namespace ir {

namespace {

using frames::Code;
using Awaits = std::vector<std::pair<uint32_t, uint32_t>>;

void await_child(Code &c, uint32_t p_task, Awaits &r_points) {
	const uint32_t ready = c.reg(Kind::Bool);
	c.emit(Op::TaskWait, ready, p_task, p_task);
	const uint32_t immediate = c.emit(Op::JumpIf, ready);
	const uint32_t pending = c.emit(Op::ReturnVoid);
	c.fn.code[immediate].b = c.pc();
	r_points.emplace_back(pending, c.pc());
	c.emit(Op::TaskRead, NONE, p_task, p_task);
}

Function method(const Module &p_module, uint32_t p_stream, uint32_t p_step, bool p_close) {
	Function f;
	f.name = p_module.classes[p_stream].name + (p_close ? "/close" : "/advance");
	f.file = p_module.functions[p_step].file;
	f.position = p_module.functions[p_step].position;
	f.owner = p_stream;
	f.parameters = f.required = 1;
	f.registers = { Kind::Obj };
	f.result = p_close ? Kind::Void : Kind::Obj;
	return f;
}

struct Active {
	uint32_t pull;
	uint32_t absent;
	uint32_t settled;
};

Active pending(Code &c) {
	const uint32_t pull = c.reg(Kind::Obj);
	const uint32_t test = c.reg(Kind::Bool);
	const uint32_t status = c.reg(Kind::I32);
	c.emit(Op::GetField, pull, 0, Streams::ACTIVE);
	c.emit(Op::ObjToBool, test, pull);
	const uint32_t absent = c.emit(Op::JumpIfNot, test);
	c.emit(Op::GetField, status, pull, async_protocol::STATUS);
	c.emit(Op::I32ToBool, test, status);
	return { pull, absent, c.emit(Op::JumpIf, test) };
}

uint32_t step(Code &c, uint32_t p_function, bool p_close) {
	const uint32_t mode = c.reg(Kind::Bool);
	const uint32_t task = c.reg(Kind::Obj);
	c.emit(Op::ConstBool, mode, p_close);
	c.fn.argument_lists.push_back({ 0, mode });
	c.emit(Op::Call, task, p_function, static_cast<uint32_t>(c.fn.argument_lists.size() - 1));
	c.emit(Op::SetField, 0, Streams::ACTIVE, task);
	return task;
}

Function advance(Module &p_module, uint32_t p_stream, uint32_t p_step) {
	Function f = method(p_module, p_stream, p_step, false);
	Code c{ f, f.position };
	const auto &fields = p_module.classes[p_stream].fields;
	if (fields.back().name == "$ownerScript") {
		const uint32_t owner = c.reg(Kind::Obj);
		c.emit(Op::GetField, owner, 0, static_cast<uint32_t>(fields.size() - 1));
		c.emit(Op::StreamOwn, 0, owner);
	}
	const auto active = pending(c);
	// Two outstanding reads could otherwise both observe the same current field.
	const uint32_t message = c.reg(Kind::Str);
	const uint32_t error = c.reg(Kind::Obj);
	const uint32_t as_any = c.reg(Kind::Any);
	const uint32_t zero = c.reg(Kind::I32);
	const uint32_t text = static_cast<uint32_t>(p_module.strings.size());
	p_module.strings.push_back("A stream already has a pending read.");
	c.emit(Op::ConstStr, message, text);
	c.emit(Op::ConstI32, zero, 0);
	c.emit(Op::New, error, p_module.type_error_class);
	f.argument_lists.push_back({ error, message, zero });
	c.emit(Op::Call, NONE, p_module.classes[p_module.type_error_class].constructor, 0);
	c.emit(Op::ToAny, as_any, error);
	c.emit(Op::Throw, as_any);
	f.code[active.absent].b = f.code[active.settled].b = c.pc();
	const uint32_t result = step(c, p_step, false);
	c.emit(Op::Return, result);
	return f;
}

Function close(Module &p_module, uint32_t p_stream, uint32_t p_step, Awaits &r_points) {
	Function f = method(p_module, p_stream, p_step, true);
	Code c{ f, f.position };
	Handler exiting;
	exiting.start = c.pc();
	const auto active = pending(c);
	c.emit(Op::TaskCancel, active.pull);
	Handler cancellation;
	cancellation.start = c.pc();
	await_child(c, active.pull, r_points);
	cancellation.end = cancellation.target = c.pc();
	cancellation.reg = c.reg(Kind::Obj);
	for (uint32_t i = 0; i < p_module.classes.size(); ++i) {
		if (p_module.classes[i].name == "Cancelled" || p_module.classes[i].name == "kumikae.concurrent.Cancelled") {
			cancellation.type = i;
			f.handlers.push_back(cancellation);
			break;
		}
	}
	f.code[active.absent].b = f.code[active.settled].b = c.pc();
	const uint32_t cleanup = step(c, p_step, true);
	await_child(c, cleanup, r_points);
	exiting.end = c.pc();
	c.emit(Op::StreamEnd, 0);
	c.emit(Op::ReturnVoid);
	exiting.target = c.pc();
	exiting.reg = c.reg(Kind::Any);
	f.handlers.push_back(exiting);
	c.emit(Op::StreamEnd, 0);
	c.emit(Op::Throw, exiting.reg);
	return f;
}

} // namespace

void stream_entries(Module &p_module, uint32_t p_stream, uint32_t p_step, uint32_t p_pull_task, uint32_t p_close_task,
		const Awaits &p_awaits) {
	Awaits closes;
	p_module.functions.push_back(advance(p_module, p_stream, p_step));
	const uint32_t close_index = static_cast<uint32_t>(p_module.functions.size());
	p_module.functions.push_back(close(p_module, p_stream, p_step, closes));
	Awaits shifted;
	for (const auto &[pending, read] : p_awaits) {
		shifted.emplace_back(pending + 1, read + 1); // The generator dispatch jump precedes its original body.
	}
	make_task_frame(p_module, p_step, p_pull_task, shifted, "");
	make_task_frame(p_module, close_index, p_close_task, closes, "");
}

} // namespace ir
} // namespace kas3
