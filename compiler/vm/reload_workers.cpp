// Prepare all owner-side roots first. Only a committed edit crosses a worker's FIFO.
#include "reload.h"
#include "workers.h"
#include "worker_wire.h"
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#include "ir_binary.h"
#endif

#include <algorithm>

namespace kas3::vm {
namespace {

bool same_parameter(const ir::Module &a, const ir::Function &before, size_t i,
		const ir::Module &b, const ir::Function &after, size_t j) {
	auto klass = [](const ir::Module &module, const ir::Function &fn, size_t at) -> std::string_view {
		const auto index = at < fn.parameter_classes.size() ? fn.parameter_classes[at] : ir::NONE;
		return index < module.classes.size() ? module.classes[index].name : std::string_view();
	};
	auto engine = [](const ir::Function &fn, size_t at) -> std::string_view {
		return at < fn.engine_types.size() ? fn.engine_types[at] : std::string_view();
	};
	return before.registers[i] == after.registers[j] && klass(a, before, i) == klass(b, after, j) && engine(before, i) == engine(after, j);
}

// A method-body edit usually keeps wire layouts intact. Reuse the ordinary packet reader
// in that case, even when thousands of replies were already queued.
bool same_wire_layout(const ir::Module &before, const ir::Module &after) {
	for (uint32_t i = 0; i < before.classes.size(); ++i) {
		const auto &a = before.classes[i];
		if (a.name != ATOMIC_CLASS && !worker_class(before, i)) continue;
		if (i >= after.classes.size()) return false;
		const auto &b = after.classes[i];
		if (a.name != b.name || a.native_base != b.native_base || a.built_in != b.built_in || a.is_interface != b.is_interface ||
				a.base != b.base || a.interfaces != b.interfaces || a.array != b.array ||
				a.table != b.table || a.dictionary != b.dictionary || a.element != b.element || a.element_check != b.element_check ||
				a.element_type != b.element_type || a.element_bare != b.element_bare || a.fields.size() != b.fields.size()) return false;
		for (size_t f = 0; f < a.fields.size(); ++f) {
			const auto &x = a.fields[f], &y = b.fields[f];
			if (x.name != y.name || x.kind != y.kind || x.klass != y.klass || x.engine_type != y.engine_type) return false;
		}
	}
	return true;
}

} // namespace

bool Reload::prepare_workers() {
	if (!from_.has_open_mailboxes()) return true;
	const auto &old = *from_.workers_;
	const auto &before = from_.worker_module(), &after = to_.worker_module();
	std::unordered_set<uint32_t> checked;
	for (const auto &fn : after.functions) {
		for (const auto &in : fn.code) if (in.op == ir::Op::WorkerOpen) checked.insert(in.b);
	}
	std::optional<bool> same_wire;
	if (!to_.workers_) to_.workers_ = std::make_unique<Workers>(to_);
	for (const auto &entry : old.entries_) {
		const std::string handler = entry.handler < before.classes.size() ? before.classes[entry.handler].name : std::string();
		auto found = classes_.find(handler);
		// Closed mailboxes have only old replies to deliver. Their handler can disappear.
		uint32_t klass = found == classes_.end() ? ir::NONE : found->second;
		if (!entry.closed) {
			const auto method = klass == ir::NONE ? ir::NONE : to_.find_method(klass, "onMessage");
			const auto &previous = before.functions[from_.find_method(entry.handler, "onMessage")];
			if (method == ir::NONE || !checked.count(klass) || after.functions[method].is_static || after.functions[method].parameters != 2 ||
					after.functions[method].result != entry.output || !same_parameter(before, previous, 1, after, after.functions[method], 1)) {
				worker_error_ = "Reload cannot rebind the active worker handler " + handler + ".";
				return false;
			}
		}
		auto *handle = object(entry.handle), *reply = object(entry.reply), *error = object(entry.error);
		auto &next = to_.workers_->entries_.emplace_back(Workers::Entry{ handle, reply, error, entry.input, entry.output, klass,
				entry.serial, entry.delivered, entry.closed, entry.previous, {}, {} });
		const auto prior = Workers::callback(before, entry.reply, entry.output);
		const auto target = Workers::callback(after, reply, entry.output);
		if (!handle || !prior || !target || !Workers::callback(after, error, ir::Kind::Str) ||
				!same_parameter(before, *prior, prior->is_static ? 1 : 2, after, *target, target->is_static ? 1 : 2)) {
			worker_error_ = "Reload cannot rebind the active worker's reply and error callbacks.";
			return false;
		}
		// A single fence suffices even when two edits arrive between posts. Untyped/object results
		// carry indices and field order from the program that encoded that particular response.
		if ((entry.output == ir::Kind::Obj || entry.output == ir::Kind::Any) && entry.delivered < entry.serial &&
				(next.previous.empty() || next.previous.back().last != entry.serial)) {
			if (!same_wire) same_wire = same_wire_layout(before, after);
			if (!*same_wire) next.previous.push_back({ entry.serial, from_.workers_->image().module });
		}
	}
	return true;
}

void Reload::commit_workers() {
	if (!from_.has_open_mailboxes()) return;
	auto &old = *from_.workers_;
	auto next = to_.workers_->entries_.begin();
	WorkerImage image = to_.workers_->image();
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
	image.packed = std::make_shared<const std::vector<uint8_t>>(ir::write_binary(*image.module));
#endif
	for (auto &entry : old.entries_) {
		while (next->transport) ++next; // Static initialization may also have opened a new mailbox.
		next->transport = std::move(entry.transport);
		next->submissions = std::move(entry.submissions);
		if (!next->closed) {
			if (to_.native_) {
				const auto method = to_.find_method(next->handler, "onMessage");
				image.handler = to_.native_->handler_code(*image.module, next->handler, method);
			}
			next->transport->reload(image, next->handler);
		} else if (!entry.closed) {
			next->transport->close();
		}
		old.release(entry);
		++next;
	}
	old.entries_.clear();
}

bool Workers::read(const Entry &p_entry, WorkerReply &p_reply, Slot &r_value, uint32_t p_class, std::string_view p_engine) {
	if (p_entry.previous.empty() || p_reply.id > p_entry.previous.front().last) {
		return read_worker_value(owner_.heap(), p_entry.output, p_reply.value, r_value, p_class, p_engine);
	}
	// Decode with the sender's class indices, then map by name, the same way as owner fields.
	Interpreter decoded(*p_entry.previous.front().module, owner_.host_);
	Slot old{};
	if (!read_worker_value(decoded.heap(), p_entry.output, p_reply.value, old)) return false;
	Reload moving(decoded, owner_, false);
	r_value = moving.carry_into(p_entry.output, p_class, p_engine, old);
	const bool ok = moving.missing().empty() && (p_entry.output != ir::Kind::Obj || !old.p || r_value.p);
	decoded.discard(p_entry.output, old);
	if (!ok) { owner_.discard(p_entry.output, r_value); r_value.bits = 0; }
	return ok;
}

} // namespace kas3::vm
