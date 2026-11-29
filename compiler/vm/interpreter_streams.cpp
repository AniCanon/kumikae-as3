#include "interpreter.h"

#include "async_protocol.h"
#include "stream_protocol.h"
#include "task_scheduler.h"

namespace kas3::vm {

using namespace ir::stream_protocol;

void Interpreter::emit_stream(Object *p_stream, Slot p_value) {
	if (!tasks_ || !tasks_->streams().connected(p_stream)) return;
	retain(p_stream);
	tasks_->streams().emit(p_stream, p_value);
	release_object(p_stream);
	resume_tasks();
}

void Interpreter::end_stream(Object *p_stream) {
	if (!tasks_ || !tasks_->streams().connected(p_stream)) return;
	retain(p_stream);
	tasks_->streams().end(p_stream);
	release_object(p_stream);
	resume_tasks();
}

void Interpreter::fail_stream(Object *p_stream, Slot p_error) {
	if (!tasks_ || !tasks_->streams().connected(p_stream)) return;
	retain(p_stream);
	tasks_->streams().fail(p_stream, p_error, true);
	release_object(p_stream);
	resume_tasks();
}

void Interpreter::stream_op(const ir::Function &, const ir::Instruction &p_in) {
	using ir::Kind;
	using ir::Op;
	auto *r = stack_.data() + frames_.back().base;
	auto *stream = static_cast<Object *>(r[p_in.a].p);
	const bool owned = p_in.op == Op::StreamOwn || p_in.op == Op::StreamEnd;
	if (!stream || module_.classes[stream->klass].name.find(owned ? "$stream:" : "$buffered:") != 0) {
		raise(module_.type_error_class, "Expected a stream.");
		return;
	}
	auto &buffers = task_scheduler().streams();
	switch (p_in.op) {
		case Op::StreamOwn: buffers.own(stream, static_cast<Object *>(r[p_in.b].p)); return;
		case Op::StreamEnd: tasks_->end_scope(stream); buffers.disown(stream); return;
		case Op::StreamResults:
			if (!buffers.results(stream, static_cast<Vector *>(r[p_in.b].p))) raise(module_.type_error_class, "Invalid task result stream.");
			return;
		case Op::StreamSignal: {
			const int32_t limit = r[p_in.c].i;
			if (limit < 0 || limit > MAX_SIGNAL_BACKLOG) {
				raise(module_.range_error_class, "Signal stream capacity is outside 0 to 65536.");
				return;
			}
			own_field(stream, LIMIT).i = limit;
			set_field(stream, SIGNAL, heap().share(Kind::Val, r[p_in.b]));
			return;
		}
		default: break;
	}
	const bool read = p_in.op == Op::StreamPull;
	auto *task = static_cast<Object *>(r[p_in.b].p);
	if (!task || module_.classes[task->klass].name != (read ? "Task.<Boolean>" : "Task")) {
		raise(module_.type_error_class, "Invalid stream request.");
		return;
	}
	if (read) {
		buffers.pull(stream, task);
	} else {
		buffers.close(stream);
		tasks_->settle(task, false, {});
	}
}

} // namespace kas3::vm
