#include "web_worker_debug.h"
#include "web_debug_site.h"
#include "interpreter.h"
#include "source_line.h"

#include <emscripten.h>

namespace kas3::vm {
namespace {

EM_JS(int, revision, (), {
	const d = Module['kas3Debugger'];
	return d && d.connected ? d.revision : 0;
});
EM_JS(bool, watches, (const char *p_source), { return Module['kas3Debugger'].watches(UTF8ToString(p_source)); });
EM_JS(bool, breakpoint, (const char *p_source, int p_line), {
	return Module['kas3Debugger'].matches(UTF8ToString(p_source), p_line);
});
EM_JS(bool, take_pause, (), {
	const d = Module['kas3Debugger'];
	const pending = d.pause;
	d.pause = false;
	return pending;
});
EM_ASYNC_JS(void, poll_controls, (), { await new Promise(resolve => setTimeout(resolve, 0)); });
EM_ASYNC_JS(int, park, (int p_reason), {
	const d = Module['kas3Debugger'];
	const frames = d.frames;
	d.frames = [];
	return await d.park(['breakpoint', 'step', 'pause'][p_reason], frames);
});

class WebDebugger final : public WorkerDebugger {
	WebDebugHook hook_;

public:
	void attach(Interpreter &p_vm, const std::atomic<bool> &, const uint64_t &p_request) override { hook_.attach(p_vm, p_request); }
};

} // namespace

bool WebDebugHook::poll_due() const { return emscripten_get_now() >= next_poll_; }

void WebDebugHook::index(Interpreter &p_vm, int p_revision) {
	const auto &module = p_vm.module();
	sites_.clear();
	for (size_t f = 0; f < module.functions.size(); ++f) {
		const auto &fn = module.functions[f];
		if (fn.file >= module.files.size() || !watches(module.files[fn.file].c_str())) continue;
		for (size_t pc = 0; pc < fn.code.size(); ++pc) {
			const auto &op = fn.code[pc];
			if (op.op != ir::Op::Stmt) continue;
			if (!breakpoint(module.files[fn.file].c_str(), ir::source_line(module, fn.file, op.position))) continue;
			if (sites_.empty()) sites_.resize(module.functions.size());
			if (sites_[f].empty()) sites_[f].resize(fn.code.size());
			sites_[f][pc] = 1;
		}
	}
	revision_ = p_revision;
}

bool WebDebugHook::statement(Interpreter &p_vm) {
	if (poll_due()) {
		poll_controls(); // Never block the browser while waiting for an editor or use shared memory.
		next_poll_ = emscripten_get_now() + 8;
	}
	const int config = revision();
	if (!config) {
		p_vm.set_statement_hook(nullptr, nullptr);
		return true;
	}
	if (config != revision_) index(p_vm, config);
	observed_request_ = *request_;
	const size_t depth = p_vm.depth();
	const auto &fn = p_vm.function_at(depth - 1);
	if (fn.file >= p_vm.module().files.size()) return true;
	if (*request_ != stepped_request_) step_ = 0;
	const bool hit = breakpoint(p_vm.module().files[fn.file].c_str(), p_vm.line_at(depth - 1));
	const bool step = step_ == 1 || (step_ == 2 && depth <= depth_) || (step_ == 3 && depth < depth_);
	const bool pause = take_pause();
	if (!hit && !step && !pause) return true;
	copy_web_worker_frames(p_vm);
	step_ = park(pause ? 2 : step ? 1 : 0);
	depth_ = depth;
	stepped_request_ = *request_;
	const int updated = revision();
	if (!updated) p_vm.set_statement_hook(nullptr, nullptr);
	else if (updated != revision_) index(p_vm, updated);
	return true;
}

void WebDebugHook::attach(Interpreter &p_vm, const uint64_t &p_request) {
	request_ = &p_request;
	next_poll_ = emscripten_get_now() + 8;
	index(p_vm, revision());
	p_vm.set_statement_hook([](Interpreter &vm, void *self) {
		return static_cast<WebDebugHook *>(self)->statement(vm);
	}, this);
}

std::shared_ptr<WorkerDebugger> make_web_worker_debugger() {
	return revision() ? std::make_shared<WebDebugger>() : nullptr;
}
} // namespace kas3::vm
