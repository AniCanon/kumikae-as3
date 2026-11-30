// Only the owning interpreter touches these objects and invokes these callbacks. The transport sees bytes.
#pragma once

#include "heap.h"
#include "worker_transport.h"
#include "worker_submissions.h"

#include <deque>
#include <list>

namespace kas3 {
namespace vm {

class Interpreter;
struct NativeCode;
class Reload;
class Workers {
	friend class Reload;
public:
	explicit Workers(Interpreter &p_owner) : owner_(p_owner) {}
	~Workers();
	bool open(Object *p_handle, uint32_t p_handler, Object *p_reply, Object *p_error, NativeCode *p_native);
	uint32_t post(Object *p_handle, ir::Kind p_kind, Slot p_value);
	void close(Object *p_handle);
	void drain(Object *p_handle = nullptr);
	bool empty() const { return entries_.empty(); }

private:
	struct Schema {
		uint32_t last;
		std::shared_ptr<const ir::Module> module;
	};
	struct Entry {
		Object *handle;
		Object *reply;
		Object *error;
		ir::Kind input;
		ir::Kind output;
		uint32_t handler;
		uint32_t serial = 0;
		uint32_t delivered = 0;
		bool closed = false;
		std::deque<Schema> previous; // Only generations with undelivered replies.
		std::unique_ptr<WorkerTransport> transport;
		WorkerSubmissions<uint32_t> submissions;
	};
	Interpreter &owner_;
	std::list<Entry> entries_;
	bool draining_ = false;
	const WorkerImage &image();
	Entry *find(Object *p_handle);
	void release(Entry &p_entry);
	static const ir::Function *callback(const ir::Module &, Object *, ir::Kind);
	bool read(const Entry &p_entry, WorkerReply &p_reply, Slot &r_value, uint32_t p_class, std::string_view p_engine);
	void deliver(Entry &p_entry, WorkerReply &p_reply);
};

} // namespace vm
} // namespace kas3
