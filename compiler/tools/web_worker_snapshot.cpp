// Copy source-level values while the AS3 activation exists. No getter, toString or deep object traversal runs.
#include "web_worker_debug.h"
#include "any.h"
#include "async_protocol.h"
#include "fields.h"
#include "interpreter.h"
#include "source_function.h"

#include <emscripten.h>

namespace kas3::vm {
namespace {

EM_JS(void, add_frame, (const char *p_file, const char *p_fn, size_t p_size, int p_line), {
	Module['kas3Debugger'].frames.push({source:UTF8ToString(p_file), function:UTF8ToString(p_fn, p_size), line:p_line,
		locals:Object.create(null), members:Object.create(null)});
});

enum Value { NIL, UNDEFINED, NUMBER, BOOLEAN, TEXT };
EM_JS(void, add_value, (bool p_member, const char *p_name, size_t p_name_size, int p_kind, double p_number, const char *p_text, size_t p_size), {
	const frames = Module['kas3Debugger'].frames;
	const target = frames[frames.length - 1][p_member ? 'members' : 'locals'];
	let value = null;
	if (p_kind === 1) value = 'undefined';
	if (p_kind === 2) value = p_number;
	if (p_kind === 3) value = !!p_number;
	if (p_kind === 4) {
		const d = Module['kas3Debugger'];
		const decoder = d.decoder || (d.decoder = new TextDecoder());
		let n = Math.min(p_size, 512);
		while (n < p_size && (HEAPU8[p_text + n] & 192) === 128) --n;
		value = decoder.decode(HEAPU8.subarray(p_text, p_text + n)) + (n < p_size ? "…" : "");
	}
	target[UTF8ToString(p_name, p_name_size)] = value;
});

void value(const ir::Module &p_module, bool p_member, std::string_view p_name, ir::Kind kind, Slot slot) {
	using ir::Kind;
	auto put = [&](Value type, double number = 0, std::string_view text = {}) {
		add_value(p_member, p_name.data(), p_name.size(), type, number, text.data(), text.size());
	};
	if (kind == Kind::Any) {
		switch (any::tag(slot)) {
			case AnyTag::Undefined: put(UNDEFINED); return;
			case AnyTag::Null: put(NIL); return;
			case AnyTag::Boolean: put(BOOLEAN, any::to_bool_payload(slot)); return;
			case AnyTag::Number: put(NUMBER, any::to_number_payload(slot)); return;
			case AnyTag::Int: put(NUMBER, any::to_int_payload(slot)); return;
			case AnyTag::Wide: put(TEXT, 0, std::to_string(static_cast<Wide *>(any::pointer(slot))->value)); return;
			case AnyTag::String: kind = Kind::Str; break;
			case AnyTag::Object: kind = Kind::Obj; break;
			case AnyTag::Godot: kind = Kind::Ref; break;
			case AnyTag::Value: kind = Kind::Val; break;
		}
		slot.p = any::pointer(slot);
	}
	switch (kind) {
		case Kind::Void: put(UNDEFINED); break;
		case Kind::I32: put(NUMBER, slot.i); break;
		case Kind::U8:
		case Kind::U32: put(NUMBER, slot.u); break;
		case Kind::F32:
		case Kind::F64: put(NUMBER, slot.d); break;
		case Kind::Bool: put(BOOLEAN, slot.b); break;
		case Kind::I64: put(TEXT, 0, std::to_string(slot.l)); break; // Do not round 64 bits through a JS number.
		case Kind::Str:
			if (slot.p) put(TEXT, 0, static_cast<Str *>(slot.p)->view());
			else put(NIL);
			break;
		case Kind::Obj:
			if (slot.p) put(TEXT, 0, "<" + p_module.classes[static_cast<Object *>(slot.p)->klass].name + ">");
			else put(NIL);
			break;
		case Kind::Val:
		case Kind::Ref:
			if (slot.p) put(TEXT, 0, "<Godot value>");
			else put(NIL);
			break;
		case Kind::Any: break;
	}
}
} // namespace

void copy_web_worker_frames(Interpreter &p_vm) {
	const auto &module = p_vm.module();
	ir::SourceStack stack;
	uint32_t frames = 0, values = 0;
	for (size_t depth = p_vm.depth(); depth && frames < 32; --depth) {
		const size_t at = depth - 1;
		const auto &fn = p_vm.function_at(at);
		if (fn.file >= module.files.size() || !stack.shows(fn.name)) continue;
		const auto name = ir::source_function(fn.name);
		add_frame(module.files[fn.file].c_str(), name.data(), name.size(), p_vm.line_at(at));
		++frames;
		Slot slot{};
		ir::Kind kind;
		for (const auto &local : fn.locals) {
			if (values >= 128) break;
			if (local.name == ir::async_protocol::DEBUG_GENERATOR || !p_vm.local_at(at, local.name, &slot, &kind)) continue;
			value(module, false, local.name, kind, slot);
			++values;
		}
		if (!p_vm.local_at(at, "this", &slot, &kind) || kind != ir::Kind::Obj || !slot.p) continue;
		auto *object = static_cast<Object *>(slot.p);
		const auto &klass = module.classes[object->klass];
		for (size_t i = !klass.native_base.empty(); i < klass.fields.size() && values < 128; ++i) {
			value(module, true, klass.fields[i].name, klass.fields[i].kind, field(klass, object, i));
			++values;
		}
	}
}
} // namespace kas3::vm
