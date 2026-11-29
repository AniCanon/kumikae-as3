#include "stream_buffers.h"

#include "interpreter.h"
#include "stream_protocol.h"
#include "task_scheduler.h"

namespace kas3::vm {

using namespace ir::stream_protocol;

StreamBuffers::~StreamBuffers() {
	for (Object *stream : signals_) {
		vm_.host_.source.drop_signal_stream(stream);
		vm_.release_object(stream);
	}
	for (const auto &entry : interests_) for (auto *stream : entry.second) vm_.release_object(stream);
	for (const auto &entry : owners_) vm_.release_object(entry.first);
}

bool StreamBuffers::waiting_signal(Object *p_task) const {
	return std::any_of(signals_.begin(), signals_.end(), [&](Object *s) { return own_field(s, ACTIVE).p == p_task; });
}

void StreamBuffers::answer(Object *p_stream, bool p_value) {
	auto *task = static_cast<Object *>(own_field(p_stream, ACTIVE).p);
	if (!task) return;
	retain(task);
	vm_.set_field(p_stream, ACTIVE, {});
	Slot result{};
	result.b = p_value;
	const bool failed = !p_value && own_field(p_stream, FAILED).b;
	if (failed) scheduler_.inherit_failure(task, p_stream, own_field(p_stream, ERROR));
	scheduler_.settle(task, failed, failed ? own_field(p_stream, ERROR) : result);
	vm_.release_object(task);
}

void StreamBuffers::pull(Object *p_stream, Object *p_task) {
	if (own_field(p_stream, ACTIVE).p) {
		vm_.raise(vm_.module().type_error_class, "A stream already has a pending read.");
		return;
	}
	Slot active{};
	active.p = p_task;
	retain(p_task);
	vm_.set_field(p_stream, ACTIVE, active);
	if (!own_field(p_stream, STARTED).b && !own_field(p_stream, ENDED).b) begin(p_stream);
	if (!own_field(p_stream, ACTIVE).p) return;
	if (own_field(p_stream, COUNT).u) {
		if (dequeue(p_stream)) answer(p_stream, true);
	} else if (own_field(p_stream, ENDED).b) {
		answer(p_stream, false);
	}
}

void StreamBuffers::disconnect(Object *p_stream) {
	if (signals_.erase(p_stream)) {
		vm_.host_.source.drop_signal_stream(p_stream);
		vm_.release_object(p_stream);
	}
	vm_.set_field(p_stream, SIGNAL, {});
}

void StreamBuffers::publish(Object *p_stream, Slot p_typed) {
	if (own_field(p_stream, ACTIVE).p) {
		const auto kind = vm_.module().classes[p_stream->klass].fields[CURRENT].kind;
		vm_.set_field(p_stream, CURRENT, vm_.heap().share(kind, p_typed));
		answer(p_stream, true);
	} else if (!enqueue(p_stream, p_typed) && vm_.failing_) {
		Slot error = vm_.pending_;
		vm_.pending_ = {};
		vm_.failing_ = false;
		fail(p_stream, error, true);
		vm_.discard(ir::Kind::Any, error);
	}
}

void StreamBuffers::emit(Object *p_stream, Slot p_any) {
	if (!signals_.count(p_stream)) return;
	if (!own_field(p_stream, LIMIT).i && own_field(p_stream, COUNT).u >= MAX_SIGNAL_BACKLOG) {
		Object *error = new_error(vm_.heap(), vm_.module().range_error_class, new_string("Signal stream backlog exceeded 65536 values."));
		fail(p_stream, any::object(error), true);
		vm_.release_object(error);
		return;
	}
	const auto &fields = vm_.module().classes[p_stream->klass].fields;
	const auto &queue = vm_.module().classes[fields[QUEUE].klass];
	Slot typed{};
	if (vm_.from_any(p_any, queue.element, queue.element_check, &typed)) {
		publish(p_stream, typed);
		vm_.discard(queue.element, typed);
	} else if (vm_.failing_) {
		const Slot error = vm_.pending_;
		vm_.failing_ = false;
		vm_.pending_ = {};
		fail(p_stream, error, true);
		vm_.discard(ir::Kind::Any, error);
	}
}

void StreamBuffers::end(Object *p_stream) {
	own_field(p_stream, ENDED).b = true;
	disconnect(p_stream);
	release_inputs(p_stream, false);
	if (!own_field(p_stream, COUNT).u) answer(p_stream, false);
}

void StreamBuffers::fail(Object *p_stream, Slot p_error, bool p_discard) {
	if (own_field(p_stream, ENDED).b) return;
	own_field(p_stream, FAILED).b = true;
	vm_.set_field(p_stream, ERROR, vm_.heap().share(ir::Kind::Any, p_error));
	if (p_discard) {
		vm_.set_field(p_stream, QUEUE, {});
		own_field(p_stream, COUNT).u = 0;
	}
	release_inputs(p_stream, true);
	end(p_stream);
}

void StreamBuffers::close(Object *p_stream) {
	own_field(p_stream, FAILED).b = false;
	own_field(p_stream, COUNT).u = 0;
	vm_.set_field(p_stream, ERROR, any::undefined());
	vm_.set_field(p_stream, CURRENT, vm_.module().classes[p_stream->klass].fields[CURRENT].kind == ir::Kind::Any ? any::undefined() : Slot{});
	vm_.set_field(p_stream, QUEUE, {});
	release_inputs(p_stream, true);
	end(p_stream);
}

} // namespace kas3::vm
