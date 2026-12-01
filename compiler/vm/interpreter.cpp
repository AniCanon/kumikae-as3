#include "interpreter_internal.h"
#include "debug_capture.h"
#include "fields.h"
#include "source_line.h"
#include "workers.h"
#include "jobs.h"
#include "parallel_loop.h"
#include "task_scheduler.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <limits>

namespace kas3 {
namespace vm {

using ir::Function;
using ir::Instruction;
using ir::Kind;
using ir::NONE;
using ir::Op;

Interpreter::Interpreter(const ir::Module &p_module, Host p_host) :
		module_(p_module), host_(p_host), named_sites_(p_module), heap_(p_module, p_host.handles, p_host.source, p_host.clock) {
	for (const std::string &constant : module_.strings) {
		strings_.push_back(new_string(constant));
	}
	null_text_ = new_string("null");
	memory_text_ = new_string(OUT_OF_MEMORY);
	for (const char *name : { "undefined", "boolean", "number", "string", "object", "function" }) {
		type_names_.push_back(new_string(name));
	}
	class_used_.assign(module_.classes.size(), 0);
	globals_.resize(module_.globals.size());
	for (size_t i = 0; i < globals_.size(); i++) {
		globals_[i] = empty_value(ir::is_floating(module_.globals[i].kind), module_.globals[i].starts_null);
	}
	prepare_engine();
}

// Each engine instruction is worked out by the host once, now, on the thread that loads the program: none
// is looked up by its name as the program runs. A function with none keeps an empty list.
void Interpreter::prepare_engine() {
	prepared_.resize(module_.functions.size());
	for (size_t f = 0; f < module_.functions.size(); f++) {
		const Function &function = module_.functions[f];
		for (size_t i = 0; i < function.code.size(); i++) {
			const Instruction &in = function.code[i];
			const char *shape = ir::op_shape(in.op);
			if (std::strchr(shape, 'E') == nullptr) {
				continue;
			}
			if (const Prepared *prepared = host_.handles.prepare(module_, function, function.code[i])) {
				prepared_[f].resize(function.code.size());
				prepared_[f][i] = EngineStep{ prepared, untyped_operand(function, function.code[i]) };
			}
		}
	}
}

void Interpreter::set_statement_hook(StatementHook p_hook, void *p_context) {
	// An alias of an empty shared_ptr borrows a pointer without allocating or assuming ownership.
	set_owned_statement_hook(p_hook, std::shared_ptr<void>(std::shared_ptr<void>(), p_context));
}

void Interpreter::set_owned_statement_hook(StatementHook p_hook, std::shared_ptr<void> p_session) {
	hook_ = p_hook;
	hook_data_ = std::move(p_session);
}

Interpreter::~Interpreter() {
	set_owned_statement_hook(nullptr, {});
	heap_.iterators.stop(heap_);
	parallel_.reset();
	stop_workers();
	tasks_.reset();
	while (!frames_.empty()) {
		pop();
	}
	for (void *kept : singletons_) {
		if (kept) {
			host_.handles.drop(kept);
		}
	}
	heap_.release_lone_functions();
	for (auto &[code, kept] : class_values_) {
		release_object(kept);
	}
	for (size_t i = 0; i < globals_.size(); i++) {
		drop(module_.globals[i].kind, globals_[i]);
	}
	if (failing_) {
		drop_any(pending_);
	}
	forget_subject();
	// With every root let go of, what is left in loops is held only by itself, or by the host.
	heap_.collector.collect();
	for (Str *constant : strings_) {
		if (release(constant)) {
			free_string(constant);
		}
	}
	for (Str *name : type_names_) {
		if (release(name)) {
			free_string(name);
		}
	}
	for (Str *character : characters_) {
		if (release(character)) {
			free_string(character);
		}
	}
	if (release(null_text_)) {
		free_string(null_text_);
	}
	if (release(memory_text_)) {
		free_string(memory_text_);
	}
}

void Interpreter::remember_constructions(bool p_native_tells) {
	// What is remembered is kept in room an object is made with: one made before has none. Native code
	// runs constructors the interpreter does not see: nothing is remembered of its objects unless it tells
	// (constructing()), and then it keeps no freed object to use again.
	if (!constructions_ && !heap_.sized() && (!native_ || p_native_tells)) {
		constructions_ = std::make_unique<Constructions>(module_, native_ != nullptr);
		heap_.constructions = constructions_.get();
	}
}

void Interpreter::constructing(uint32_t p_function, const Slot *p_arguments, size_t p_count) {
	if (constructions_ && p_function < module_.functions.size()) {
		// What its first values are is the chain's to say again: native code tells of no other class.
		(void)constructions_->begun(p_function, p_arguments, p_count);
	}
}

void Interpreter::clear_globals() {
	if (native_) {
		native_->clear_globals();
	}
	for (size_t i = 0; i < globals_.size(); i++) {
		Slot value = globals_[i];
		globals_[i].bits = 0;
		drop(module_.globals[i].kind, value);
	}
	forget_subject();
}

int Interpreter::line_at(size_t p_frame) const {
	const Frame &frame = frames_[p_frame];
	const Function &function = module_.functions[frame.function];
	uint32_t pc = frame.pc < function.code.size() ? frame.pc : (uint32_t)function.code.size() - 1;
	// A frame that is waiting for a call to return is at the instruction after the call.
	if (p_frame + 1 < frames_.size() && pc > 0) {
		pc--;
	}
	uint32_t position = function.code.empty() ? function.position : function.code[pc].position;
	return static_cast<int>(ir::source_line(module_, function.file, position));
}

bool Interpreter::push(uint32_t p_function, const Slot *p_arguments, size_t p_count, uint32_t p_result) {
	const Function &function = module_.functions[p_function];
	if (frames_.size() >= MAX_FRAMES) {
		stack_overflow();
		return false;
	}
	Frame frame;
	frame.function = p_function;
	frame.pc = 0;
	frame.base = stack_.size();
	frame.result = p_result;
	frame.arguments = (uint32_t)p_count;
	Slot zero;
	zero.bits = 0;
	// The arguments may live in stack_ itself, which is about to grow: copy them first.
	Slot arguments[16];
	std::vector<Slot> many;
	const Slot *source = p_arguments;
	if (p_count <= 16) {
		std::copy(p_arguments, p_arguments + p_count, arguments);
		source = arguments;
	} else {
		many.assign(p_arguments, p_arguments + p_count);
		source = many.data();
	}
	// With a rest parameter, the arguments past the others (untyped) are its Array.
	const size_t fixed = function.rest ? function.parameters - 1 : function.parameters;
	Vector *rest = nullptr;
	if (function.rest) {
		rest = fresh_vector(module_.array_class, p_count > fixed ? p_count - fixed : 0);
		if (!rest) {
			return false;
		}
		for (size_t i = fixed; i < p_count; i++) {
			slots_of(rest)[i - fixed] = share(Kind::Any, source[i]);
		}
		frame.arguments = static_cast<uint32_t>(std::min(p_count, fixed));
	}
	const size_t extras = function.takes_extra && p_count > function.parameters ? p_count - function.parameters : 0;
	frame.extras = static_cast<uint32_t>(extras);
	frame.arguments = static_cast<uint32_t>(std::min<size_t>(frame.arguments, function.parameters));
	stack_.resize(stack_.size() + function.registers.size() + extras, zero);
	for (size_t i = 0; i < extras; i++) {
		stack_[frame.base + function.registers.size() + i] = share(Kind::Any, source[function.parameters + i]);
	}
	size_t count = std::min<size_t>(std::min<size_t>(p_count, fixed), function.registers.size());
	for (size_t i = 0; i < count; i++) {
		stack_[frame.base + i] = share(function.registers[i], source[i]);
	}
	if (rest) {
		stack_[frame.base + fixed].p = rest; // Its one reference, the frame's.
	}
	// (A frame whose body is native code is told of by that code, where it is built to tell.)
	if (constructions_ && !native_) {
		frame.constructs = constructions_->begun(p_function, source, p_count);
	}
	frames_.push_back(frame);
	return true;
}

void Interpreter::pop() {
	// Giving up a register can call back into the interpreter, which pushes and pops frames above this
	// one: nothing is kept across a drop but the frame's place.
	const size_t index = frames_.size() - 1;
	const size_t base = frames_[index].base;
	const Function &function = module_.functions[frames_[index].function];
	for (size_t i = 0; i < function.registers.size(); i++) {
		if (held(function.registers[i])) {
			Slot value = stack_[base + i];
			stack_[base + i].bits = 0;
			drop(function.registers[i], value);
		}
	}
	for (size_t i = 0; i < frames_[index].extras; i++) {
		const size_t at = base + function.registers.size() + i;
		Slot value = stack_[at];
		stack_[at].bits = 0;
		drop_any(value);
	}
	stack_.resize(base);
	frames_.resize(index);
	while (!kept_traces_.empty() && kept_traces_.back().depth > frames_.size()) {
		kept_traces_.pop_back(); // Kept for a frame that is gone.
	}
}

// A call: the function named, or for a virtual call the one the object's own class has in that slot.
// The arguments are copied out of their registers first, since the new frame may move the stack.
void Interpreter::enter(const Function &p_function, const Instruction &p_in, const Slot *p_registers) {
	const std::vector<uint32_t> &list = p_function.argument_lists[p_in.c];
	uint32_t target = p_in.b;
	if (p_in.op == Op::CallVirtual) {
		const Object *object = list.empty() ? nullptr : static_cast<const Object *>(p_registers[list[0]].p);
		if (!object) {
			raise_null();
			return;
		}
		target = module_.classes[object->klass].methods[p_in.b];
	} else if (p_in.op == Op::CallInterface) {
		target = interface_function(list.empty() ? nullptr : static_cast<const Object *>(p_registers[list[0]].p), p_in.b);
		if (target == NONE) {
			return;
		}
	}
	Slot few[16];
	std::vector<Slot> many;
	Slot *values = few;
	if (list.size() > 16) {
		many.resize(list.size());
		values = many.data();
	}
	for (size_t i = 0; i < list.size(); i++) {
		values[i] = p_registers[list[i]];
	}
	push(target, values, list.size(), p_in.a);
}

// A function is done. Its value, if it gives one, goes to the caller's register, or to whoever called in
// from outside, or nowhere.
void Interpreter::leave(const Function &p_function, const Instruction &p_in, const Slot *p_registers, size_t p_depth, Slot *r_result) {
	Slot value;
	value.bits = 0;
	const Kind kind = p_function.result;
	const bool gives = p_in.op == Op::Return;
	if (gives) {
		value = share(kind, p_registers[p_in.a]);
	}
	const uint32_t result = frames_.back().result;
	if (frames_.back().constructs) {
		constructions_->constructed(static_cast<Object *>(stack_[frames_.back().base].p));
	}
	pop();
	if (gives && result != NONE && frames_.size() > p_depth) {
		const Frame &caller = frames_.back();
		const Kind wanted = module_.functions[caller.function].registers[result];
		if (wanted == Kind::Any && kind != Kind::Any) {
			// Called through a function value: what it gives is untyped.
			Slot typed = value;
			value = to_any(kind, typed);
			drop(kind, typed);
		}
		put(wanted, stack_[caller.base + result], value);
	} else if (gives && frames_.size() == p_depth && r_result) {
		*r_result = value; // The caller from outside takes it, with its reference.
	} else if (gives && held(kind)) {
		drop(kind, value); // Nobody wants it.
	}
}

// One entry from outside: runs the function to its end. An error is reported to the host and cleared, so
// that the next entry starts clean; an error that was already on its way out when this entry began is put
// back afterwards.
bool Interpreter::call_within(uint32_t p_function, const Slot *p_arguments, size_t p_count, Slot *r_result) {
	if (stack_used_up()) {
		stack_overflow();
		return false;
	}
	const size_t depth = frames_.size();
	entering();
	entries_++;
	const bool ok = push(p_function, p_arguments, p_count, NONE) && run(depth, r_result);
	entries_--;
	return ok;
}

bool Interpreter::call(uint32_t p_function, const Slot *p_arguments, size_t p_count, Slot *r_result, Object *p_resuming) {
	const Slot outer_error = pending_;
	const bool outer_failing = failing_;
	std::string outer_trace = std::move(trace_);
	size_t outer_lines = trace_lines_;
	std::optional<Site> outer_site;
	if (outer_lines) outer_site = std::move(thrown_at_);
	bool outer_stopped = stopped_;
	bool outer_halted = halted_;
	pending_.bits = 0;
	failing_ = false;
	trace_.clear();
	trace_lines_ = 0;
	stopped_ = false;
	halted_ = false;
	// An error already carried for the instruction beneath (an earlier listener's) is that call's: set
	// aside, so that what this call's own engine calls carry is judged and raised on its own.
	Carried outer_carried;
	const bool aside = carried_.held;
	if (aside) {
		outer_carried = std::move(carried_);
		carried_ = Carried();
	}

	size_t depth = frames_.size();
	bool ok = false;
	if (stack_used_up()) {
		stack_overflow();
	} else {
		entering();
		entries_++;
		ok = push(p_function, p_arguments, p_count, NONE) && run(depth, r_result);
		entries_--;
	}
	// This program's code is running an instruction beneath this call: the error goes back to it, as Flash
	// has an error in a listener come out of the dispatch that ran it. Only the first: a later listener's
	// error, with one already carried, is reported here, where it happened.
	const bool carry = !ok && (depth > 0 || direct_ > 0) && failing_ && !outer_failing && !outer_stopped && !aside;
	if (!ok && p_resuming) {
		// Time limits and debugger stops bypass every AS3 handler, including the generated TaskFail.
		// Preserve the error before restoring the outer invocation and wake this task's awaiters.
		const Slot value = failing_ ? pending_ : cancelled_value();
		AsyncFailure origin{ trace_, thrown_at_.function, thrown_at_.file, thrown_at_.line };
		task_scheduler().settle(p_resuming, true, value, &origin);
		if (!failing_) drop_any(value);
	}
	if (!ok && !carry) {
		if (p_resuming && failing_) drop_any(pending_); // The failed task owns the report.
		else report();
	}
	if (carried_.held) {
		report_carried(); // Carried inside this call and taken back by nothing: reported here, as it would have been.
	}
	if (carry) {
		carried_.held = true;
		carried_.error = pending_;
		carried_.trace = std::move(trace_);
		carried_.lines = trace_lines_;
		carried_.at = thrown_at_;
		carried_.stopped = stopped_;
		carried_.frames = depth;
		carries_++;
	} else if (aside) {
		carried_ = std::move(outer_carried);
	}
	pending_ = outer_error;
	failing_ = outer_failing;
	trace_ = std::move(outer_trace);
	trace_lines_ = outer_lines;
	if (outer_site) thrown_at_ = std::move(*outer_site);
	// Stopped, the instruction that made the engine's call ends as soon as it can: run() raises the error
	// there (raise_carried()). Nothing on the path that succeeds looks for it.
	stopped_ = outer_stopped || carry;
	halted_ = outer_halted;
	return ok;
}

// The class and the bases above it that have not been used yet, the class first.
static std::vector<uint32_t> unused_chain(const ir::Module &p_module, std::vector<uint8_t> &r_used, uint32_t p_class) {
	std::vector<uint32_t> chain;
	for (uint32_t at = p_class; at != NONE && !r_used[at]; at = p_module.classes[at].base) {
		r_used[at] = 1; // Marked before anything runs: a class that reads itself in a circle sees defaults.
		chain.push_back(at);
	}
	return chain;
}

// The class and every class that extends it are unused again.
void Interpreter::forget_class(uint32_t p_class) {
	for (size_t i = 0; i < module_.classes.size(); i++) {
		for (uint32_t at = (uint32_t)i; at != NONE; at = module_.classes[at].base) {
			if (at == p_class) {
				class_used_[i] = 0;
				break;
			}
		}
	}
}

void Interpreter::use_class(uint32_t p_class) {
	// Pushed last runs first: the base class's fields are set before the subclass's.
	for (uint32_t klass : unused_chain(module_, class_used_, p_class)) {
		uint32_t initializer = module_.classes[klass].static_init;
		if (initializer != NONE && !push(initializer, nullptr, 0, NONE)) {
			forget_class(klass); // No room to run it. What was pushed is forgotten as its frames are left.
			return;
		}
	}
}

bool Interpreter::use_class_now(uint32_t p_class) {
	std::vector<uint32_t> chain = unused_chain(module_, class_used_, p_class);
	for (size_t i = chain.size(); i-- > 0;) {
		uint32_t initializer = module_.classes[chain[i]].static_init;
		if (initializer != NONE && !call(initializer, nullptr, 0)) {
			forget_class(chain[i]); // And with it the subclasses that were waiting their turn.
			return false;
		}
	}
	return true;
}

bool Interpreter::local_at(size_t p_frame, std::string_view p_name, Slot *r_value, Kind *r_kind) const {
	if (p_frame >= frames_.size()) return false;
	const auto &fn = function_at(p_frame);
	const auto *var = fn.local(p_name);
	if (const auto captured = debug_capture(*this, p_frame, p_name, var != nullptr)) {
		const auto &type = module_.classes[captured->object->klass];
		*r_kind = type.fields[captured->field].kind;
		*r_value = field(type, captured->object, captured->field);
		return true;
	}
	if (!var) return false;
	*r_value = stack_[frames_[p_frame].base + var->reg];
	*r_kind = fn.registers[var->reg];
	return true;
}

bool Interpreter::set_local_at(size_t p_frame, std::string_view p_name, Kind p_kind, Slot p_value) {
	if (p_frame >= frames_.size() || p_name == "this") return false;
	const auto &fn = function_at(p_frame);
	const auto *var = fn.local(p_name);
	if (const auto captured = debug_capture(*this, p_frame, p_name, var != nullptr)) {
		const auto &member = module_.classes[captured->object->klass].fields[captured->field];
		if (member.constant || member.kind != p_kind) return false;
		if (p_kind == Kind::Obj && p_value.p && (member.klass == NONE || !is_class(static_cast<Object *>(p_value.p), member.klass))) return false;
		set_field(captured->object, captured->field, share(p_kind, p_value));
		return true;
	}
	if (!var || var->access != ir::Local::Writable || fn.registers[var->reg] != p_kind) return false;
	if (p_kind == Kind::Obj && p_value.p && (var->klass == NONE || !is_class(static_cast<Object *>(p_value.p), var->klass))) return false;
	put(p_kind, stack_[frames_[p_frame].base + var->reg], share(p_kind, p_value));
	return true;
}

bool Interpreter::start() {
	if (started_) {
		return true;
	}
	// The constants are made with the interpreter, which can't raise: a program missing one does not run,
	// now or later.
	const auto missing = [](const std::vector<Str *> &p_strings) {
		return std::find(p_strings.begin(), p_strings.end(), nullptr) != p_strings.end();
	};
	if (!null_text_ || !memory_text_ || missing(strings_) || missing(type_names_)) {
		host_.output.error(OUT_OF_MEMORY);
		return false;
	}
	started_ = true;
	if (isolated_) return true; // Package initializers belong to the main program.
	bool ok = true;
	for (uint32_t initializer : module_.initializers) {
		ok = ok && call(initializer, nullptr, 0);
	}
	return ok;
}

bool Interpreter::call_method(Object *p_object, std::string_view p_name, const Slot *p_arguments, size_t p_count, Slot *r_result) {
	uint32_t method = p_object ? find_method(p_object->klass, p_name) : NONE;
	if (method == NONE) {
		return false;
	}
	std::vector<Slot> arguments(p_count + 1);
	arguments[0].bits = 0;
	arguments[0].p = p_object;
	for (size_t i = 0; i < p_count; i++) {
		arguments[i + 1] = p_arguments[i];
	}
	return call(method, arguments.data(), arguments.size(), r_result);
}

bool Interpreter::run_program() {
	if (!start()) {
		return false;
	}
	if (module_.entry_class == NONE) {
		return true;
	}
	Object *entry = construct(module_.entry_class);
	if (!entry) {
		return false;
	}
	release_object(entry);
	return true;
}

} // namespace vm
} // namespace kas3
