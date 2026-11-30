#include "async_protocol.h"
#include "source_function.h"
// Errors in generated code: raising, catching, the stack trace, and the report of one nothing caught.
// Each follows what the interpreter does (vm/interpreter_errors.cpp), so that both say the same.
#include "native_host.h"

#include "stack.h"

#include <algorithm>

namespace kas3 {
namespace rt {

using ir::Kind;

namespace {

// "\tat Main/update()[Main.as:12]"
std::string site_line(const Host &p_host, uint32_t p_function, uint32_t p_line) {
	// The module's names for the files: the embedder's, where it compiled the program itself.
	const ir::Function &function = p_host.module.functions[p_function];
	const std::string file = function.file < p_host.module.files.size() ? p_host.module.files[function.file] : "?";
	return "\tat " + std::string(ir::source_function(function.name)) + "()[" + file + ":" + std::to_string(p_line) + "]";
}

// A function that an error leaves, added to its trace: a runaway recursion has thousands, and the first
// few and a count say as much.
void traced(Host &r_host, uint32_t p_function, uint32_t p_line, std::string *r_trace, size_t *r_lines, uint32_t *r_last) {
	const uint32_t previous = std::exchange(*r_last, p_function);
	if (*r_lines && previous < r_host.module.functions.size() && !ir::SourceStack::shows_above(
			r_host.module.functions[previous].name, r_host.module.functions[p_function].name)) return;
	if (*r_lines < vm::Interpreter::MAX_TRACE) {
		*r_trace += site_line(r_host, p_function, p_line) + "\n";
	}
	(*r_lines)++;
}

// An object in the library's own words for it (an Error's name and message), whatever its class says.
std::string object_words(Host &r_host, Object *p_object) {
	const Slot object = slot(p_object);
	const Slot words = r_host.builtin(Builtin::ObjectText, &object);
	Str *text = static_cast<Str *>(words.p);
	std::string out = text ? std::string(text->view()) : std::string(vm::OUT_OF_MEMORY);
	release(&r_host.context, text);
	return out;
}

// The error on its way out, as its report begins.
std::string error_text(Host &r_host) {
	const Slot error = r_host.context.pending;
	if (vm::any::is_engine(error)) {
		Str *text = r_host.handles.text(vm::any::pointer(error));
		std::string out = text ? std::string(text->view()) : std::string(vm::OUT_OF_MEMORY);
		release(&r_host.context, text);
		return out;
	}
	if (vm::any::tag(error) != vm::AnyTag::Object) {
		return vm::any::text(error).value_or(std::string());
	}
	// Put aside while the library is asked for the object's words.
	r_host.context.failing = false;
	std::string out = object_words(r_host, static_cast<Object *>(vm::any::pointer(error)));
	if (r_host.context.failing) {
		r_host.interpreter->discard(Kind::Any, r_host.context.pending);
	}
	r_host.context.pending = error;
	r_host.context.failing = true;
	return out;
}

// Whether the function is the constructor of Error or of a class that extends it.
bool error_constructor(const Host &p_host, uint32_t p_function) {
	const uint32_t owner = p_host.program.functions[p_function].owner;
	if (owner == NONE || p_host.program.classes[owner].constructor != p_function) {
		return false;
	}
	for (uint32_t at = owner; at != NONE; at = p_host.program.classes[at].base) {
		if (at == p_host.program.known.error) {
			return true;
		}
	}
	return false;
}

} // namespace

bool overdue(Context *c) {
	Host &host = *c->host;
	return host.limit.look([&](uint32_t p_limit) { host.asked->raise(host.module.error_class, vm::timeout_message(p_limit)); });
}

bool stack_overflow(Context *c) {
	// Asked by the watch, and not by the depth or the stack themselves: the call goes on if it has time left.
	if (c->host->limit.asked()) {
		if (overdue(c)) {
			return true;
		}
		if (c->depth < MAX_DEPTH && !vm::stack_below(c->stack_floor.load(std::memory_order_relaxed))) {
			return false;
		}
	}
	c->host->library().raise_overflow();
	return true;
}

void raise_null(Context *c) {
	const Slot nothing = empty();
	c->host->builtin(Builtin::NullCheck, &nothing);
}

bool call_failed(Context *c) {
	c->listener_failed = false;
	Host &host = *c->host;
	if (host.held.active) {
		// Kept by Host::enter() for this call: this function's now, with the trace it had.
		host.held.active = false;
		host.waiting.push_back(std::move(host.held.error));
		host.restore();
		return true;
	}
	if (c->failing) {
		return true; // It never left the context: the interpreter was not given it.
	}
	vm::NativeError carried;
	if (!host.interpreter->take_carried(&carried)) {
		return false; // It was reported where it happened, or a thunk has given it out already.
	}
	// The error is this function's now, with the trace it had: the reverse of Host::hand_over().
	c->pending = carried.error;
	c->failing = true;
	host.trace = std::move(carried.trace);
	host.trace_lines = carried.lines;
	host.last_frame = carried.last_frame;
	host.thrown_function = NONE;
	for (uint32_t i = 0; i < host.program.function_count && !carried.function.empty(); i++) {
		if (host.module.functions[i].name + "()" == carried.function) {
			host.thrown_function = i;
			host.thrown_line = static_cast<uint32_t>(carried.line);
			break;
		}
	}
	return true;
}

void out_of_memory(Context *c) {
	// The library raises it, and words it: asked for an object's text with no memory to write it in.
	vm::fail_allocations(1);
	const Slot nothing = empty();
	c->host->builtin(Builtin::ObjectText, &nothing);
}

void throw_value(Context *c, Slot p_any) {
	c->pending = shared(c, p_any);
	c->failing = true;
}

void rethrow(Context *c, Slot p_any, uint32_t p_register, bool *r_traced) {
	Host &host = *c->host;
	throw_value(c, p_any);
	for (size_t i = host.kept.size(); i-- > 0 && host.kept[i].depth == c->depth;) {
		if (host.kept[i].reg == p_register) {
			host.trace = std::move(host.kept[i].trace);
			host.trace_lines = host.kept[i].lines;
			host.thrown_function = host.kept[i].origin;
			host.thrown_line = host.kept[i].line;
			host.last_frame = host.kept[i].last_frame;
			host.await_site = std::move(host.kept[i].await_site);
			host.kept.erase(host.kept.begin() + static_cast<std::ptrdiff_t>(i));
			*r_traced = true; // The function's line, where the error was thrown, is in.
			return;
		}
	}
	auto &failures = host.interpreter->heap().task_failures;
	if (failures && c->frames && c->frames->async_task) {
		if (auto saved = failures->take_cleanup(c->frames->async_task, p_register)) {
			host.await_failure(std::move(saved->origin));
			host.trace_lines = saved->lines;
			*r_traced = true;
		}
	}
}

bool catches(Context *c, uint32_t p_type) {
	Host &host = *c->host;
	if (host.stopped || host.carried || host.limit.up) {
		return false; // Nothing generated code holds yet (see thunk()), or Error #1502, which nothing catches.
	}
	if (p_type == NONE) {
		return true;
	}
	const Slot error = c->pending;
	if (p_type < host.program.class_count) {
		return vm::any::tag(error) == vm::AnyTag::Object && is_class(c, static_cast<const Object *>(vm::any::pointer(error)), p_type);
	}
	// One of the ANY_IS_ codes, which follow one another as the host's thunks for them do.
	const uint32_t which = p_type == ir::ANY_IS_INT64 ? static_cast<uint32_t>(Builtin::IsInt64) : static_cast<uint32_t>(Builtin::IsInt) + (p_type - ir::ANY_IS_INT);
	c->failing = false;
	const bool is = host.builtin(static_cast<Builtin>(which), &error).b;
	c->pending = error;
	c->failing = true;
	return is;
}

Slot caught(Context *c, uint32_t p_function, uint32_t p_line, uint32_t p_register, uint8_t p_mode, bool *r_traced) {
	Host &host = *c->host;
	auto awaited = std::exchange(host.await_site, {});
	const bool traced_here = *r_traced || awaited.has_value();
	const bool known = host.trace_lines && host.thrown_function != NONE;
	const uint32_t origin = known ? host.thrown_function : p_function;
	const uint32_t line = known ? host.thrown_line : p_line;
	if (p_mode == 1) {
		KeptTrace kept{ c->depth, p_register, host.trace, host.trace_lines, origin, line, host.last_frame, std::move(awaited) };
		if (!traced_here) {
			traced(host, p_function, p_line, &kept.trace, &kept.lines, &kept.last_frame);
		}
		if (c->frames && c->frames->function == p_function && c->frames->async_task) {
			const auto &fn = host.module.functions[origin];
			vm::AsyncFailure report{ std::move(kept.trace), std::string(ir::source_function(fn.name)) + "()",
				fn.file < host.module.files.size() ? host.module.files[fn.file] : "?", static_cast<int32_t>(line) };
			if (kept.await_site) {
				report.function = std::move(kept.await_site->function);
				report.file = std::move(kept.await_site->file);
				report.line = kept.await_site->line;
			}
			host.interpreter->heap().failure_records(host.output).cleanups[c->frames->async_task][p_register] = { std::move(report), kept.lines };
		} else {
			// A finally that catches again replaces what it kept: one left behind is never taken by another.
			bool replaced = false;
			for (size_t i = host.kept.size(); i-- > 0 && host.kept[i].depth == kept.depth && !replaced;) {
				if (host.kept[i].reg == kept.reg) {
					host.kept[i] = kept;
					replaced = true;
				}
			}
			if (!replaced) {
				host.kept.push_back(std::move(kept));
			}
		}
	}
	if (p_mode == 2) {
		const Slot thrown = c->pending;
		const bool cancelled = vm::any::tag(thrown) == vm::AnyTag::Object &&
				ir::async_protocol::is_cancelled(host.module.classes[static_cast<Object *>(vm::any::pointer(thrown))->klass]);
		if (!cancelled) {
			const auto &fn = host.module.functions[origin];
			if (awaited) host.caught_async = { host.trace, std::move(awaited->function), std::move(awaited->file), awaited->line };
			else host.caught_async = { host.trace, std::string(ir::source_function(fn.name)) + "()", fn.file < host.module.files.size() ? host.module.files[fn.file] : "?", static_cast<int32_t>(line) };
			if (!traced_here) traced(host, p_function, p_line, &host.caught_async.trace, &host.trace_lines, &host.last_frame);
			host.caught_value = thrown;
		}
	}
	*r_traced = false;
	const Slot error = c->pending;
	c->pending = empty();
	c->failing = false;
	host.trace.clear();
	host.trace_lines = 0;
	return error;
}

void leave_failed(Context *c, uint32_t p_function, uint32_t p_line, bool p_traced) {
	if (!p_traced && c->host->trace_lines == 0) {
		c->host->thrown_function = p_function;
		c->host->thrown_line = p_line;
	}
	if (!p_traced) {
		traced(*c->host, p_function, p_line, &c->host->trace, &c->host->trace_lines, &c->host->last_frame);
	}
}

void forget_kept(Context *c) {
	std::vector<KeptTrace> &kept = c->host->kept;
	while (!kept.empty() && kept.back().depth > c->depth) {
		kept.pop_back();
	}
}

void Host::await_failure(vm::AsyncFailure p_report) {
	trace = std::move(p_report.trace);
	last_frame = context.frames ? context.frames->function : NONE;
	trace_lines = static_cast<size_t>(std::count(trace.begin(), trace.end(), '\n'));
	await_site = vm::Site{ std::move(p_report.function), std::move(p_report.file), p_report.line };
}

vm::AsyncFailure Host::take_async_failure(Slot p_error) {
	if (caught_value.bits != p_error.bits) return {};
	caught_value = {};
	return std::exchange(caught_async, {});
}

static void append_stack(const Host &p_host, const StackFrame *frame, std::string &r_text) {
	ir::SourceStack stack;
	for (size_t lines = 0; frame && lines < vm::Interpreter::MAX_TRACE; frame = frame->below) {
		if (!stack.shows(p_host.module.functions[frame->function].name)) continue;
		++lines;
		r_text += "\n" + site_line(p_host, frame->function, frame->line);
	}
}

void Host::append_debug_stack(std::string &r_text) const {
	append_stack(*this, context.frames, r_text);
}

std::string Host::stack_text(Object *p_error, bool p_skip_constructors) {
	std::string text = object_words(*this, p_error);
	const StackFrame *frame = context.frames;
	while (p_skip_constructors && frame && error_constructor(*this, frame->function)) {
		frame = frame->below;
	}
	append_stack(*this, frame, text);
	return text;
}

Str *error_stack(Context *c, Object *p_error) {
	return vm::new_string(c->host->stack_text(p_error, true));
}

void Host::report() {
	if (!stopped) {
		if (trace_lines > vm::Interpreter::MAX_TRACE) {
			trace += "\t... " + std::to_string(trace_lines - vm::Interpreter::MAX_TRACE) + " more\n";
		}
		std::string text = error_text(*this) + "\n" + trace;
		while (!text.empty() && text.back() == '\n') {
			text.pop_back();
		}
		output.error(text);
	}
	interpreter->discard(Kind::Any, context.pending);
	context.pending = empty();
	context.failing = false;
	trace.clear();
	trace_lines = 0;
}

} // namespace rt
} // namespace kas3
