#include "iterator_finalizers.h"

#include "interpreter.h"

namespace kas3::vm {

IteratorFinalizers::IteratorFinalizers(const ir::Module &p_module) {
	for (uint32_t i = 0; i < p_module.classes.size(); ++i) {
		const auto &type = p_module.classes[i];
		if (type.name.compare(0, 10, "$sequence:") && type.name.compare(0, 8, "$stream:")) continue;
		if (type.base >= p_module.classes.size() || type.methods.size() < 2) continue;
		const auto state = p_module.classes[type.base].fields.size();
		if (state >= type.fields.size() || type.fields[state].name != "$state" || type.fields[state].kind != ir::Kind::I32) continue;
		if (states_.empty()) states_.resize(p_module.classes.size(), ir::NONE);
		states_[i] = static_cast<uint32_t>(state);
	}
}

bool IteratorFinalizers::defer(Object *p_frame) {
	if (!enabled_ || !is_iterator(p_frame->klass) || own_field(p_frame, states_[p_frame->klass]).i <= 0) return false;
	retain(p_frame);
	pending_.push_back(p_frame);
	return true;
}

void IteratorFinalizers::drain(Interpreter &p_vm) {
	std::vector<Object *> batch;
	batch.swap(pending_); // A drop from a finally belongs to the next drain.
	for (Object *frame : batch) {
		Slot receiver{}, result{};
		receiver.p = frame;
		const uint32_t close = p_vm.module().classes[frame->klass].methods[1];
		if (p_vm.call_function(close, &receiver, 1, &result)) p_vm.discard(p_vm.module().functions[close].result, result);
		p_vm.release_object(frame);
	}
}

void IteratorFinalizers::stop(Heap &p_heap) {
	enabled_ = false;
	for (auto *frame : pending_) p_heap.release_object(frame);
	pending_.clear();
}

} // namespace kas3::vm
