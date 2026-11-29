// Only the owning interpreter touches these objects and invokes these callbacks. The transport sees bytes.
#pragma once

#include "heap.h"
#include "worker_transport.h"

#include <list>

namespace kas3 {
namespace vm {

class Interpreter;
struct NativeCode;
class Workers {
public:
	explicit Workers(Interpreter &p_owner) : owner_(p_owner) {}
	~Workers();
	bool open(Object *p_handle, uint32_t p_handler, Object *p_reply, Object *p_error, NativeCode *p_native);
	uint32_t post(Object *p_handle, ir::Kind p_kind, Slot p_value);
	void close(Object *p_handle);
	void drain(Object *p_handle = nullptr);
	bool empty() const { return entries_.empty(); }

private:
	struct Entry {
		Object *handle;
		Object *reply;
		Object *error;
		ir::Kind input;
		ir::Kind output;
		uint32_t serial = 0;
		std::unique_ptr<WorkerTransport> transport;
	};
	Interpreter &owner_;
	std::list<Entry> entries_;
	bool draining_ = false;
	Entry *find(Object *p_handle);
	void release(Entry &p_entry);
	void deliver(const Entry &p_entry, WorkerReply &p_reply);
};

} // namespace vm
} // namespace kas3
