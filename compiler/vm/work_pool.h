// An embedder lends threads for bounded jobs and joined parallel groups. The owner retains all callback data.
#pragma once

#include <chrono>
#include <cstdint>

namespace kas3::vm {

class WorkPool {
public:
	using Ticket = int64_t;
	using Entry = void (*)(void *);
	using GroupEntry = void (*)(void *, uint32_t);
	static constexpr Ticket INVALID = -1;
	virtual ~WorkPool() = default;
	virtual unsigned capacity() const = 0; // Budget for background jobs, shared with other engine work.
	// A group that the caller must join can have a different priority and thread budget.
	virtual unsigned group_capacity() const { return capacity(); }
	// Return a borrowed pool thread to the engine between jobs once this slice has elapsed.
	virtual std::chrono::milliseconds slice() const { return std::chrono::milliseconds(4); }
	virtual Ticket submit(Entry p_entry, void *p_data) = 0;
	virtual bool complete(Ticket p_ticket) = 0;
	virtual void join(Ticket p_ticket) = 0; // Reap an accepted job exactly once, including on shutdown.
	virtual bool group(GroupEntry p_entry, void *p_data, uint32_t p_count) = 0; // All callbacks finish before return.
};

} // namespace kas3::vm
