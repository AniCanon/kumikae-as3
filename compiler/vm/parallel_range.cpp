#include "parallel_range.h"

#include "interpreter.h"
#include "parallel_numbers.h"
#include "parallel_packet.h"

#include <algorithm>

namespace kas3::vm {
namespace {
struct Slice {
	uint32_t klass, length;
	const uint8_t *original;
	size_t size;
	std::vector<uint64_t> storage; // Keep every numeric representation aligned for its VM vector view.
};

bool bindings(RangeReader &p_in, const ir::Module &p_module, std::vector<Slice> &p_views,
		ParallelCapture &r_capture, unsigned p_depth) {
	if (p_depth > 128 || !p_in.read(r_capture.klass)) return false;
	if (r_capture.klass == ir::NONE) return p_in.read(r_capture.scalar.bits);
	if (r_capture.klass >= p_module.classes.size()) return false;
	const auto &type = p_module.classes[r_capture.klass];
	if (type.element != ir::Kind::Void) {
		uint32_t id;
		if (!p_in.read(id) || id >= p_views.size() || p_views[id].klass != r_capture.klass) return false;
		r_capture.places = p_views[id].storage.data();
		r_capture.length = p_views[id].length;
		return true;
	}
	if (type.fields.empty() || type.fields[0].name != "$outer" || type.fields[0].kind != ir::Kind::Obj) return false;
	r_capture.fields.resize(type.fields.size());
	for (size_t i = 0; i < r_capture.fields.size(); ++i) {
		auto &field = r_capture.fields[i];
		if (!bindings(p_in, p_module, p_views, field, p_depth + 1)) return false;
		if (field.klass != ir::NONE && type.fields[i].kind != ir::Kind::Obj) return false;
	}
	return true;
}

bool slices(RangeReader &p_in, const ir::Module &p_module, uint32_t p_count, std::vector<Slice> &r_views) {
	uint32_t views;
	if (!p_in.read(views) || views > (p_in.bytes.size() - p_in.at) / 8) return false;
	for (uint32_t i = 0; i < views; ++i) {
		uint32_t klass, length;
		if (!p_in.read(klass) || !p_in.read(length) || klass >= p_module.classes.size() || length > p_count) return false;
		const auto &type = p_module.classes[klass];
		if (type.element == ir::Kind::Void || ir::is_held(type.element) || type.element_bare != ir::Bare::None) return false;
		size_t width = place_size(type.element == ir::Kind::U8, narrow_places(type));
		if (length > (p_in.bytes.size() - p_in.at) / width) return false;
		const size_t size = length * width;
		const auto *bytes = p_in.take(size);
		Slice view{ klass, length, bytes, size, {} };
		view.storage.resize(size / 8 + (size % 8 != 0));
		if (size) std::memcpy(view.storage.data(), bytes, size);
		r_views.push_back(std::move(view));
	}
	return true;
}
} // namespace

bool is_parallel_packet(const WorkerBytes &p_bytes) {
	uint32_t marker;
	return p_bytes.scalar.job == ir::NONE && RangeReader{ p_bytes }.read(marker) && marker == ir::NONE;
}

WorkerReply execute_parallel_range(Interpreter &p_vm, uint32_t p_id, const WorkerBytes &p_bytes,
		const std::atomic<bool> *p_stop, std::string &p_error) {
	WorkerReply reply{ p_id, {}, "Invalid parallel range packet." };
	RangeReader input{ p_bytes, sizeof(uint32_t) };
	uint32_t function, begin, count;
	const auto &module = p_vm.module();
	if (!input.read(function) || function >= module.functions.size() || !input.read(begin) || !input.read(count) ||
			begin > INT32_MAX || count > INT32_MAX - begin) return reply;
	const auto &fn = module.functions[function];
	if (!matches_callback(fn, ir::Kind::Void, 1, [](size_t) { return ir::Kind::I32; })) return reply;
	std::vector<Slice> views;
	ParallelCapture environment;
	if (!slices(input, module, count, views) || !bindings(input, module, views, environment, 0) || !input.done()) return reply;
	const auto numbers = ParallelNumbers::prepare(module, fn, environment, count);
	auto *receiver = numbers ? nullptr : restore_environment(p_vm.heap(), environment);
	if (!numbers && environment.klass != ir::NONE && !receiver) return reply;
	Slot args[2]{}, result{};
	args[0].p = receiver;
	reply.error.clear();
	p_error.clear();
	for (uint32_t start = 0; start < count;) {
		const auto end = std::min(start + 1024, count);
		if (p_stop && p_stop->load(std::memory_order_relaxed)) { reply.error = "Parallel range cancelled."; break; }
		if (numbers) numbers->run(start, end, begin);
		else for (uint32_t i = start; i < end; ++i) {
			args[1].i = static_cast<int32_t>(begin + i);
			p_vm.set_parallel_index(args[1].i, static_cast<int32_t>(begin));
			if (!p_vm.call_function(function, args + fn.is_static, fn.is_static ? 1 : 2, &result)) {
				reply.error = p_error.empty() ? "Parallel range failed." : p_error;
				break;
			}
		}
		if (!reply.error.empty()) break;
		start = end;
	}
	p_vm.set_parallel_index(-1);
	if (receiver) p_vm.release_object(receiver);
	if (reply.error.empty()) for (const auto &view : views) {
		const bool changed = view.size && std::memcmp(view.original, view.storage.data(), view.size);
		range_word(reply.value, static_cast<uint8_t>(changed));
		if (changed) range_data(reply.value, view.storage.data(), view.size);
	}
	return reply;
}

} // namespace kas3::vm
