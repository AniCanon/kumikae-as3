#include "stream_buffers.h"

#include "interpreter.h"
#include "async_protocol.h"
#include "stream_protocol.h"
#include "task_scheduler.h"

namespace kas3::vm {

void StreamBuffers::own(Object *p_stream, Object *p_owner) {
	if (p_owner && owners_.emplace(p_stream, p_owner).second) {
		owned_[p_owner].insert(p_stream);
		vm_.heap().iterators.owners = this;
	}
}

void StreamBuffers::disown(Object *p_stream) {
	auto owner = owners_.extract(p_stream);
	if (!owner) return;
	auto found = owned_.find(owner.mapped());
	found->second.erase(p_stream);
	if (found->second.empty()) owned_.erase(found);
}

void StreamBuffers::owner_freed(Object *p_owner) {
	auto found = owned_.extract(p_owner);
	if (!found) return;
	// A finally can release another stream from this same owner.
	for (Object *stream : found.mapped()) {
		retain(stream);
		owners_.erase(stream);
	}
	for (Object *stream : found.mapped()) {
		auto *active = static_cast<Object *>(own_field(stream, ir::stream_protocol::ACTIVE).p);
		Slot receiver{}, closed{};
		receiver.p = stream;
		const auto &type = vm_.module().classes[stream->klass];
		// Closing cancels a pending read. Deliver that cancellation during PREDELETE so cleanup sees live children.
		if (vm_.call_function(type.methods[1], &receiver, 1, &closed)) {
			if (active && scheduler_.cancellation_requested(active)) scheduler_.cancel_now(active);
			scheduler_.resume_ready();
			vm_.discard(ir::Kind::Obj, closed);
		}
		vm_.release_object(stream);
	}
}

} // namespace kas3::vm
