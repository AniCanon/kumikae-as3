// Calls (lower_calls.cpp): what a call is (a method or a function of the program, a conversion, `trace`,
// `super(...)`, or one that another part of the lowering takes: Godot's, the library's, through a value),
// and a call's arguments as the function's parameters expect them. A helper the lowerer makes where it
// needs one, with the lowerer's own state.
#pragma once

#include "lowerer.h"

namespace kas3 {
namespace ir {

class Calls {
	Lowerer &l_;

	uint32_t atomic_method(Call *p_call, Member *p_member);
	uint32_t run_job(Call *p_call);
	uint32_t worker_method(Call *p_call, Member *p_member);
	uint32_t super_call(Call *p_call);
	uint32_t cast(Call *p_call, Symbol *p_type, Kind p_want);
	// Whether Godot has a name for the type, by which a value is checked to be of it.
	bool kind_named(const Type *p_type);
	// Error(x), RegExp(x), Date(x): what the library's class does when it is called. Nothing for any other.
	std::optional<uint32_t> class_function(Call *p_call, Symbol *p_type);
	uint32_t trace_call(Call *p_call);
	friend class Tasks;
	uint32_t script_call(Call *p_call, Symbol *p_symbol, uint32_t p_function, const Type *p_immediate = nullptr, Op p_dispatch = Op::Call);
	uint32_t symbol_call(Call *p_call, Symbol *p_symbol, Kind p_want);
	uint32_t written_value(Expr *p_value, Kind p_conversion, uint32_t p_position);

public:
	explicit Calls(Lowerer &p_lowerer) :
			l_(p_lowerer) {}

	uint32_t call(Call *p_call, Kind p_want);

	// The arguments of a call as the function's parameters expect them, defaults filled in.
	void call_arguments(FunctionDecl *p_function, const List<Expr *> &p_arguments, uint32_t p_position, std::vector<uint32_t> &r_list);

	uint32_t call_result(Symbol *p_function, uint32_t p_position, Kind *r_kind);

	// A conversion written as a call, `int(x)`, or with `new`, `new String(x)`: of the one argument, or
	// with none the type's empty value (0, false, "").
	uint32_t conversion_of(const List<Expr *> &p_arguments, Kind p_conversion, uint32_t p_position);

	void constructor_arguments(Symbol *p_class, const List<Expr *> &p_arguments, uint32_t p_position, std::vector<uint32_t> &r_list);
};

} // namespace ir
} // namespace kas3
