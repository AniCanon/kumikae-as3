#include "stream_buffers.h"

#include "async_protocol.h"
#include "interpreter.h"
#include "stream_protocol.h"
#include "task_scheduler.h"

namespace kas3::vm {

using namespace ir::stream_protocol;
namespace task = ir::async_protocol;

bool StreamBuffers::results(Object *p_stream, Vector *p_tasks) {
	const auto &classes = vm_.module().classes;
	if (!p_tasks || classes[p_tasks->klass].element != ir::Kind::Obj) return false;
	const auto kind = classes[p_stream->klass].fields[CURRENT].kind;
	for (uint32_t i = 0; i < p_tasks->length; ++i) {
		auto *child = static_cast<Object *>(place(p_tasks, i).p);
		if (!child) return false;
		const auto &fields = classes[child->klass].fields;
		if (fields.size() <= task::ERROR || fields[task::STATUS].name != "$status" || fields[task::RESULT].kind != kind) return false;
	}
	Vector *inputs = vector_new(vm_.library_, p_tasks->klass, p_tasks->length, true);
	if (!inputs) return false;
	for (uint32_t i = 0; i < inputs->length; ++i) {
		const auto child = place(p_tasks, i);
		retain(static_cast<Object *>(child.p));
		set_place(inputs, i, child);
	}
	Slot owned{};
	owned.p = inputs;
	vm_.set_field(p_stream, INPUTS, owned);
	own_field(p_stream, LEFT).u = inputs->length;
	return true;
}

void StreamBuffers::begin(Object *p_stream) {
	own_field(p_stream, STARTED).b = true;
	auto *inputs = static_cast<Vector *>(own_field(p_stream, INPUTS).p);
	if (!inputs) {
		void *signal = own_field(p_stream, SIGNAL).p;
		if (signal && vm_.host_.source.stream_signal(vm_, p_stream, signal, own_field(p_stream, LIMIT).i)) {
			signals_.insert(p_stream);
			retain(p_stream);
		} else {
			end(p_stream);
		}
		return;
	}
	if (!inputs->length) {
		end(p_stream);
		return;
	}
	struct Completed { uint64_t order; Object *child; };
	std::vector<Completed> completed;
	for (uint32_t i = 0; i < inputs->length; ++i) {
		auto *child = static_cast<Object *>(place(inputs, i).p);
		if (own_field(child, task::STATUS).i == task::PENDING) {
			interests_[child].push_back(p_stream);
			retain(p_stream);
		} else {
			const auto &fields = vm_.module().classes[child->klass].fields;
			const auto order = fields.size() > task::COMPLETION_ORDER && fields[task::COMPLETION_ORDER].name == "$completedAt"
					? own_field(child, task::COMPLETION_ORDER).bits : 0;
			completed.push_back({ order, child });
		}
	}
	std::stable_sort(completed.begin(), completed.end(), [](const auto &a, const auto &b) { return a.order < b.order; });
	retain(inputs); // A failed result releases the stream's snapshot even while this loop is traversing it.
	for (const auto &entry : completed) receive(p_stream, entry.child);
	vm_.release_object(inputs);
}

void StreamBuffers::notify(Object *p_child) {
	auto entry = interests_.extract(p_child);
	if (!entry) return;
	for (Object *stream : entry.mapped()) {
		receive(stream, p_child);
		vm_.release_object(stream);
	}
}

void StreamBuffers::receive(Object *p_stream, Object *p_child) {
	if (own_field(p_stream, ENDED).b) return;
	scheduler_.observed(p_child);
	if (own_field(p_child, task::STATUS).i == task::FAILED) {
		fail(p_stream, own_field(p_child, task::ERROR), false);
		return;
	}
	publish(p_stream, own_field(p_child, task::RESULT));
	if (!--own_field(p_stream, LEFT).u) end(p_stream);
}

void StreamBuffers::release_inputs(Object *p_stream, bool p_cancel) {
	auto *inputs = static_cast<Vector *>(own_field(p_stream, INPUTS).p);
	if (!inputs) return;
	for (uint32_t i = 0; i < inputs->length; ++i) {
		auto *child = static_cast<Object *>(place(inputs, i).p);
		auto it = interests_.find(child);
		if (it != interests_.end()) {
			auto &streams = it->second;
			auto other = std::remove(streams.begin(), streams.end(), p_stream);
			for (auto each = other; each != streams.end(); ++each) vm_.release_object(p_stream);
			streams.erase(other, streams.end());
			if (streams.empty()) interests_.erase(it);
		}
		if (p_cancel) scheduler_.cancel(child);
	}
	vm_.set_field(p_stream, INPUTS, {});
}

} // namespace kas3::vm
