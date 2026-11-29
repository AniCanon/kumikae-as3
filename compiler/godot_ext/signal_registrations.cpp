// Reuse the storage of a completed registration only after the last Godot callable or inbox entry
// has given up its weak reference. A copied callable can never wake a later wait in the same block.
#include "signal_inbox.h"

#include <cstddef>
#include <new>

namespace kas3::signal_inbox {
namespace {

struct Block { Block *next; };
class Blocks {
	std::mutex mutex_;
	Block *head_ = nullptr;
	size_t count_ = 0;
	size_t bytes_ = 0;
	static constexpr size_t LIMIT = 2048;

public:
	~Blocks() {
		while (head_) {
			Block *old = head_;
			head_ = old->next;
			::operator delete(old);
		}
	}
	void *take(size_t p_bytes) {
		std::lock_guard<std::mutex> lock(mutex_);
		if (!bytes_) bytes_ = p_bytes;
		if (p_bytes != bytes_ || !head_) return ::operator new(p_bytes);
		auto *result = head_;
		head_ = result->next;
		--count_;
		return result;
	}
	void put(void *p_block, size_t p_bytes) {
		// The final weak reference can belong to an emitter on another thread.
		std::lock_guard<std::mutex> lock(mutex_);
		if (p_bytes != bytes_ || count_ == LIMIT) {
			::operator delete(p_block);
			return;
		}
		head_ = new (p_block) Block{ head_ };
		++count_;
	}
};

template <class T>
struct Allocator {
	using value_type = T;
	std::shared_ptr<Blocks> blocks;
	explicit Allocator(std::shared_ptr<Blocks> p_blocks) : blocks(std::move(p_blocks)) {}
	template <class U> Allocator(const Allocator<U> &p_other) : blocks(p_other.blocks) {}
	template <class U> bool operator==(const Allocator<U> &p_other) const { return blocks == p_other.blocks; }
	template <class U> bool operator!=(const Allocator<U> &p_other) const { return blocks != p_other.blocks; }
	T *allocate(size_t p_count) {
		static_assert(alignof(T) <= alignof(std::max_align_t) && sizeof(T) >= sizeof(Block));
		return static_cast<T *>(blocks->take(sizeof(T) * p_count));
	}
	void deallocate(T *p_place, size_t p_count) { blocks->put(p_place, sizeof(T) * p_count); }
};
} // namespace

Registration new_registration() {
	static const auto blocks = std::make_shared<Blocks>();
	return std::allocate_shared<Wait>(Allocator<Wait>{ blocks });
}

} // namespace kas3::signal_inbox
