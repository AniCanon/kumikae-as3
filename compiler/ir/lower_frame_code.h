// IR shared by lazy sequences and async functions: typed spills, saved arguments and register remapping.
#pragma once

#include "lower_sequence_live.h"

namespace kas3 {
namespace ir {
namespace frames {

constexpr uint32_t OFFSET = 2; // The frame and one control register precede the source registers.
struct Code {
	Function &fn;
	uint32_t position;
	uint32_t reg(Kind p_kind) {
		fn.registers.push_back(p_kind);
		return static_cast<uint32_t>(fn.registers.size() - 1);
	}
	uint32_t pc() const { return static_cast<uint32_t>(fn.code.size()); }
	uint32_t emit(Op p_op, uint32_t p_a = 0, uint32_t p_b = 0, uint32_t p_c = 0) {
		fn.code.push_back({ p_op, p_a, p_b, p_c, position });
		return pc() - 1;
	}
};

void copy_body(Function &r_step, const Function &p_source);
Function factory(const Function &p_source, uint32_t p_class, const SequenceSpills &p_spills, uint32_t p_resume = NONE, bool p_owned = false);
Function boxed_await_entry(const Function &p_function, uint32_t p_source_function, std::string p_name);
uint32_t none_again(Code &p_code, uint32_t p_state, uint32_t p_test, uint32_t p_bool, uint32_t p_number);
Class layout(const Module &p_module, const Function &source, uint32_t p_base, const SequenceSpills &spills,
		std::string_view p_source, std::string_view p_prefix, std::string_view p_layout = {});
void restore(Code &code, const Function &p_source, const SequenceSpills &p_spills, uint32_t p_current = NONE, Kind p_element = Kind::Void);

} // namespace frames
} // namespace ir
} // namespace kas3
