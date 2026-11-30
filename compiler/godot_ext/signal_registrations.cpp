// The bounded pool can survive its static owner while an external Godot callable retains a record.
#include "signal_inbox.h"

#include <cstddef>
#include <new>

namespace kas3::signal_inbox {

// Fifty thousand sleeping registrations should add at most 3.1 MiB of records on a 64-bit host.
static_assert(sizeof(void *) != 8 || sizeof(Wait) <= 64, "signal registration grew: measure PendingAwaits");
struct Block { Block *next; };
class Blocks {
	std::mutex mutex_;
	Block *head_ = nullptr;
	size_t count_ = 0;
	size_t active_ = 0;
	std::shared_ptr<Blocks> keep_; // One shared lifetime for the active records, including late external callables.
	static constexpr size_t LIMIT = 2048;

public:
	~Blocks() {
		while (head_) {
			Block *old = head_;
			head_ = old->next;
			::operator delete(old);
		}
	}
	void *take(const std::shared_ptr<Blocks> &p_owner) {
		std::lock_guard<std::mutex> lock(mutex_);
		if (!active_++) keep_ = p_owner;
		if (!head_) return ::operator new(sizeof(Wait));
		auto *result = head_;
		head_ = result->next;
		--count_;
		return result;
	}
	void put(void *p_block) {
		std::shared_ptr<Blocks> last;
		std::lock_guard<std::mutex> lock(mutex_);
		if (!--active_) last = std::move(keep_);
		if (count_ == LIMIT) {
			::operator delete(p_block);
			return;
		}
		head_ = new (p_block) Block{ head_ };
		++count_;
	}
};

std::mutex &Wait::mutex() const {
	// Snapshotting listeners on different foreign threads does not require a lock per idle wait.
	static std::mutex stripes[64];
	return stripes[(reinterpret_cast<uintptr_t>(this) >> 4) % 64];
}

void Wait::release() {
	if (references.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
	auto *owner = pool;
	this->~Wait();
	owner->put(this);
}

Registration new_registration() {
	static const auto blocks = std::make_shared<Blocks>();
	auto *wait = new (blocks->take(blocks)) Wait;
	wait->pool = blocks.get();
	return Registration::take(wait);
}

} // namespace kas3::signal_inbox
