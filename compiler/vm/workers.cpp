#include "workers.h"

#include "interpreter.h"
#include "worker_values.h"

namespace kas3 {
namespace vm {
const ir::Function *Workers::callback(const ir::Module &p_module, Object *p_callback, ir::Kind p_kind) {
	if (!p_callback || p_callback->klass != p_module.function_class) return nullptr;
	uint32_t index = static_cast<uint32_t>(own_field(p_callback, ir::FUNCTION_INDEX).i);
	if (index >= p_module.functions.size()) return nullptr;
	const auto &function = p_module.functions[index];
	return matches_callback(function, ir::Kind::Void, 2, [&](size_t i) { return i ? p_kind : ir::Kind::U32; }) ? &function : nullptr;
}

Workers::~Workers() {
	for (auto &entry : entries_) release(entry);
}

void Workers::release(Entry &p_entry) {
	p_entry.transport.reset();
	owner_.release_object(p_entry.handle);
	owner_.release_object(p_entry.reply);
	owner_.release_object(p_entry.error);
}

const WorkerImage &Workers::image() {
	auto &image = owner_.worker_image_;
	if (!image.module) image.module = std::make_shared<ir::Module>(owner_.worker_module());
	return image;
}

Workers::Entry *Workers::find(Object *p_handle) {
	for (auto &entry : entries_) {
		if (entry.handle == p_handle) return &entry;
	}
	return nullptr;
}

// Selecting the handler alone would let a constructor or a static initializer enter unchecked code.
WorkerCode NativeCode::handler_code(const ir::Module &p_module, uint32_t p_class, uint32_t p_method) {
	if (p_class >= p_module.classes.size() || p_method >= p_module.functions.size()) return {};
	const auto handler = worker_code(p_method);
	if (!handler.open) return {};
	for (auto i = p_class; i != ir::NONE; i = p_module.classes[i].base) {
		if (i >= p_module.classes.size()) return {};
		const auto &type = p_module.classes[i];
		if (!type.native_base.empty()) return {};
		for (auto fn : { type.constructor, type.static_init }) {
			if (fn == ir::NONE) continue;
			const auto code = worker_code(fn);
			if (code.open != handler.open || code.program != handler.program) return {};
		}
	}
	return handler;
}

bool Workers::open(Object *p_handle, uint32_t p_handler, Object *p_reply, Object *p_error, NativeCode *p_native) {
	const auto &module = owner_.module();
	if (!p_handle || find(p_handle) || p_handler >= module.classes.size()) return false;
	uint32_t index = owner_.find_method(p_handler, "onMessage");
	if (index >= module.functions.size()) return false;
	const auto &method = module.functions[index];
	if (method.is_static || method.parameters != 2 || !callback(module, p_reply, method.result) ||
			!callback(module, p_error, ir::Kind::Str)) return false;
	const auto &generation = image();
	const auto &source = *generation.module;
	const auto code = p_native ? p_native->handler_code(source, p_handler, index) : WorkerCode{};
	auto transport = open_worker_transport(source, p_handler, owner_.time_limit(), code, generation);
	if (!transport) return false;
	entries_.push_back({ p_handle, p_reply, p_error, method.registers[1], method.result, p_handler, 0, 0, false, {}, std::move(transport), {} });
	retain(p_handle);
	retain(p_reply);
	retain(p_error);
	return true;
}

uint32_t Workers::post(Object *p_handle, ir::Kind p_kind, Slot p_value) {
	Entry *entry = find(p_handle);
	if (!entry || !entry->transport || entry->serial == UINT32_MAX || entry->input != p_kind) return 0;
	WorkerBytes bytes;
	if (!write_worker_value(owner_.module(), p_kind, p_value, bytes, &owner_.heap().handles) ||
			!entry->transport->post(entry->serial + 1, std::move(bytes))) return 0;
	const auto id = ++entry->serial;
	if (owner_.hook_) {
		const auto &frame = owner_.frames_.back();
		const auto &fn = owner_.module().functions[frame.function];
		entry->submissions.record(id, frame.function, fn.code[frame.pc - 1].position, image().module);
	}
	return id;
}

void Workers::close(Object *p_handle) {
	if (Entry *entry = find(p_handle)) {
		entry->closed = true;
		if (entry->transport) entry->transport->close();
	}
}

void Workers::deliver(Entry &p_entry, WorkerReply &p_reply) {
	Slot args[3], result;
	args[1].bits = args[2].bits = result.bits = 0;
	args[1].u = p_reply.id;
	Object *target = p_entry.reply;
	ir::Kind kind = p_entry.output;
	if (p_reply.error.empty()) {
		const auto &callee = *callback(owner_.module(), target, kind);
		const size_t value = callee.is_static ? 1 : 2;
		const auto klass = value < callee.parameter_classes.size() ? callee.parameter_classes[value] : ir::NONE;
		if (!read(p_entry, p_reply, args[2], klass,
				value < callee.engine_types.size() ? callee.engine_types[value] : std::string_view())) {
			p_reply.error = "The worker reply did not match the callback's declared type.";
		}
	}
	p_entry.submissions.finish(p_reply.id, owner_.module(), &p_reply.error);
	if (!p_reply.error.empty()) {
		target = p_entry.error;
		kind = ir::Kind::Str;
		args[2].p = new_string(p_reply.error);
	}
	p_entry.delivered = p_reply.id;
	if (!p_entry.previous.empty() && p_reply.id == p_entry.previous.front().last) p_entry.previous.pop_front();
	uint32_t index = static_cast<uint32_t>(own_field(target, ir::FUNCTION_INDEX).i);
	bool bound = !owner_.module().functions[index].is_static;
	args[0] = own_field(target, ir::FUNCTION_FIRST);
	owner_.call_function(index, args + !bound, bound ? 3 : 2, &result);
	owner_.discard(kind, args[2]);
}

void Workers::drain(Object *p_handle) {
	if (draining_) return; // A reply can post, close or ask to drain again.
	draining_ = true;
	size_t remaining = entries_.size();
	size_t delivered = 0;
	while (remaining && !entries_.empty() && delivered < 64) {
		--remaining;
		auto it = entries_.begin();
		entries_.splice(entries_.end(), entries_, it);
		if (!it->transport || (p_handle && it->handle != p_handle)) continue;
		WorkerReply reply;
		while (it->transport->poll(reply)) {
			deliver(*it, reply);
			++delivered;
			if (!p_handle) {
				remaining = entries_.size(); // Another round can make progress. Rotate after each reply.
				break;
			}
			if (delivered == 64) break;
		}
		if (it->transport->finished()) {
			release(*it);
			entries_.erase(it);
		}
	}
	draining_ = false;
}

} // namespace vm
} // namespace kas3
