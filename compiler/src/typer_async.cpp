#include "typer.h"

namespace kas3 {

const Type *Typer::awaited(Expr *p_value, uint32_t p_offset) {
	const Type *type = expression(p_value);
	if (type->kind == Type::Task) {
		return type->element;
	}
	if (type->kind == Type::Instance && godot_ && type->symbol->package == godot_ && type->symbol->name == "Signal") {
		return any_;
	}
	if (type->kind != Type::Unknown) {
		error(p_offset, "await requires a Task or a Godot signal");
	}
	return unknown_;
}

} // namespace kas3
