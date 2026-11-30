#include "lower_streams.h"
#include "lower_frame_code.h"
#include "lower_sequences.h"
#include "lower_tasks.h"
#include "lower_sequence_frames.h"

namespace kas3 {
namespace ir {

uint32_t Streams::base(const Type *p_stream) {
	if (const auto known = l_.stream_classes_.find(p_stream); known != l_.stream_classes_.end()) {
		return known->second;
	}
	const Type *element = p_stream->element;
	Kind kind = Kind::Any;
	l_.kind_of(element, &kind);
	Field current{ "$current", kind };
	if (kind == Kind::Obj) {
		current.klass = l_.check_for(element, kind).value_or(NONE);
	}
	if (is_engine(kind) && element->symbol) {
		current.engine_type = godot_name(element->symbol->name, {}).value_or("");
	}
	const uint32_t pull = Tasks(l_).base(l_.compilation_.task_type(l_.compilation_.instance_type(l_.boolean_)));
	const uint32_t closed = Tasks(l_).base(l_.compilation_.task_type(l_.compilation_.void_type()));
	Class stream;
	stream.name = "Stream.<" + Sequences(l_).element_name(element) + ">";
	stream.fields = { std::move(current), { "$active", Kind::Obj, pull } };
	const uint32_t index = static_cast<uint32_t>(l_.module_.classes.size());
	l_.stream_classes_[p_stream] = index;
	for (const bool close : { false, true }) {
		Function method;
		method.name = stream.name + (close ? "/$close" : "/$advance");
		method.owner = index;
		method.file = l_.file(l_.unit_);
		method.parameters = method.required = 1;
		method.result = Kind::Obj;
		method.registers = { Kind::Obj, Kind::Obj, Kind::Bool };
		frames::Code code{ method, 0 };
		code.emit(Op::New, 1, close ? closed : pull);
		code.emit(Op::ConstBool, 2, 0);
		code.emit(Op::TaskComplete, 1, close ? NONE : 2);
		code.emit(Op::Return, 1);
		stream.methods.push_back(static_cast<uint32_t>(l_.module_.functions.size()));
		l_.module_.functions.push_back(std::move(method));
	}
	l_.module_.classes.push_back(std::move(stream));
	return index;
}

uint32_t Streams::buffered(const Type *p_stream) {
	if (const auto found = l_.buffered_stream_classes_.find(p_stream); found != l_.buffered_stream_classes_.end()) {
		return found->second;
	}
	const uint32_t parent = base(p_stream);
	const uint32_t queue = l_.vector_class(l_.compilation_.vector_type(p_stream->element)).value();
	const uint32_t pull = Tasks(l_).base(l_.compilation_.task_type(l_.compilation_.instance_type(l_.boolean_)));
	const uint32_t close = Tasks(l_).base(l_.compilation_.task_type(l_.compilation_.void_type()));
	Class stream;
	stream.base = parent;
	stream.name = "$buffered:" + l_.module_.classes[parent].name;
	stream.fields = l_.module_.classes[parent].fields;
	Field signal{ "$signal", Kind::Val };
	signal.engine_type = "Signal";
	stream.fields.insert(stream.fields.end(), {
			{ "$queue", Kind::Obj, queue }, { "$head", Kind::U32 }, { "$count", Kind::U32 }, { "$limit", Kind::I32 },
			{ "$inputs", Kind::Obj }, signal, { "$started", Kind::Bool }, { "$ended", Kind::Bool },
			{ "$failed", Kind::Bool }, { "$error", Kind::Any }, { "$remaining", Kind::U32 } });
	const uint32_t index = static_cast<uint32_t>(l_.module_.classes.size());
	l_.buffered_stream_classes_[p_stream] = index;
	for (const bool closing : { false, true }) {
		Function method;
		method.owner = index;
		method.name = stream.name + (closing ? "/close" : "/advance");
		method.file = l_.file(l_.unit_);
		method.parameters = method.required = 1;
		method.result = Kind::Obj;
		method.registers = { Kind::Obj, Kind::Obj };
		frames::Code code{ method, 0 };
		code.emit(Op::New, 1, closing ? close : pull);
		code.emit(closing ? Op::StreamClose : Op::StreamPull, 0, 1);
		code.emit(Op::Return, 1);
		stream.methods.push_back(static_cast<uint32_t>(l_.module_.functions.size()));
		l_.module_.functions.push_back(std::move(method));
	}
	l_.module_.classes.push_back(std::move(stream));
	return index;
}

uint32_t Streams::signal(Expr *p_signal, Expr *p_capacity, const Type *p_type, uint32_t p_offset) {
	const uint32_t signal = l_.expression(p_signal, Kind::Val);
	const uint32_t capacity = p_capacity ? l_.expression(p_capacity, Kind::I32) : l_.default_value(Kind::I32, p_offset);
	const uint32_t stream = l_.reg(Kind::Obj);
	l_.vector_class(l_.compilation_.instance_type(l_.array_)); // Several emitted arguments form one AS3 Array.
	l_.emit(Op::New, p_offset, stream, buffered(p_type));
	l_.emit(Op::StreamSignal, p_offset, stream, signal, capacity);
	return stream;
}

void Streams::finish(FunctionDecl *p_decl) {
	const auto &text = l_.unit_->source.text();
	const auto source = std::string_view(text).substr(p_decl->offset, p_decl->end - p_decl->offset);
	const uint32_t stream = base(l_.result_type_);
	const uint32_t pull = Tasks(l_).base(l_.compilation_.task_type(l_.compilation_.instance_type(l_.boolean_)));
	const uint32_t close = Tasks(l_).base(l_.compilation_.task_type(l_.compilation_.void_type()));
	make_stream_frame(l_.module_, l_.function_index_, stream, l_.yields_, l_.awaits_, source, pull, close, l_.debugging_);
}

} // namespace ir
} // namespace kas3
