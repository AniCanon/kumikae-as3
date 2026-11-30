#include "parallel_numbers.h"

#include <algorithm>
#include <array>

namespace kas3::vm {

std::optional<ParallelNumbers> ParallelNumbers::prepare(const ir::Module &p_module, const ir::Function &p_function,
		const ParallelCapture &p_environment, uint32_t p_count) {
	using ir::Kind;
	using ir::Op;
	if (p_environment.klass >= p_module.classes.size() || p_function.is_static || p_function.parameters != 2 ||
			p_function.registers.size() < 2 || p_function.registers[0] != Kind::Obj || p_function.registers[1] != Kind::I32 ||
			!p_function.handlers.empty() || p_function.code.empty() || p_function.code.back().op != Op::ReturnVoid) return std::nullopt;
	// Keep the per-lane working set bounded. Bigger callbacks can still run in the interpreter.
	if (p_function.code.size() > 256 || (!p_function.parameter_classes.empty() &&
			p_function.parameter_classes[0] != ir::NONE && p_function.parameter_classes[0] != p_environment.klass)) return std::nullopt;
	const auto &fields = p_module.classes[p_environment.klass].fields;
	struct Value {
		uint32_t number = ir::NONE; // Index of the step that produces these lanes.
		Slot *places = nullptr;
	};
	std::vector<Value> values(p_function.registers.size());
	ParallelNumbers plan;
	plan.steps_.push_back({ Action::Index });
	values[1].number = 0;
	bool stored = false;
	for (size_t pc = 0; pc + 1 < p_function.code.size(); ++pc) {
		const auto &in = p_function.code[pc];
		if (in.op == Op::Stmt) continue;
		if (in.a >= values.size()) return std::nullopt;
		// The environment and the callback's original index must remain unchanged.
		if (in.a < 2 && in.op != Op::VecSet) return std::nullopt;
		const auto number = [&](uint32_t reg) { return reg < values.size() ? values[reg].number : ir::NONE; };
		const auto view = [&](uint32_t reg) { return reg < values.size() ? values[reg].places : nullptr; };
		Step step{ Action::Constant };
		switch (in.op) {
			case Op::ConstI32: step.constant = static_cast<int32_t>(in.b); break;
			case Op::ConstU32: step.constant = in.b; break;
			case Op::ConstF64:
				if (in.b >= p_module.numbers.size()) return std::nullopt;
				step.constant = p_module.numbers[in.b];
				break;
			case Op::GetField: {
				if (in.b != 0 || in.c >= fields.size() || in.c >= p_environment.fields.size()) return std::nullopt;
				const auto &capture = p_environment.fields[in.c];
				switch (fields[in.c].kind) {
					case Kind::Obj:
						if (capture.klass >= p_module.classes.size() || p_module.classes[capture.klass].element != Kind::F64 ||
								!capture.places || capture.length < p_count) return std::nullopt;
						values[in.a] = { ir::NONE, static_cast<Slot *>(capture.places) };
						continue;
					case Kind::F64: step.constant = capture.scalar.d; break;
					case Kind::I32: step.constant = capture.scalar.i; break;
					case Kind::U32: step.constant = capture.scalar.u; break;
					default: return std::nullopt;
				}
			} break;
			case Op::Move:
				if (in.b >= values.size()) return std::nullopt;
				values[in.a] = values[in.b];
				continue;
			case Op::U32ToF64: case Op::I32ToF64:
				if (number(in.b) == ir::NONE) return std::nullopt;
				values[in.a] = { number(in.b), nullptr }; // All 32-bit integers are exactly representable here.
				continue;
			case Op::VecGet:
				if (number(in.c) != 0 || p_function.registers[in.c] != Kind::I32 || !view(in.b)) return std::nullopt;
				step.action = Action::Read;
				step.places = view(in.b);
				break;
			case Op::VecSet:
				if (number(in.b) != 0 || p_function.registers[in.b] != Kind::I32 || !view(in.a) || number(in.c) == ir::NONE) return std::nullopt;
				plan.steps_.push_back({ Action::Store, number(in.c), 0, 0, view(in.a) });
				stored = true;
				continue;
			case Op::NegF64:
				if (number(in.b) == ir::NONE) return std::nullopt;
				step.action = Action::Negate;
				step.left = number(in.b);
				break;
			case Op::AddF64: case Op::SubF64: case Op::MulF64: case Op::DivF64:
				if (number(in.b) == ir::NONE || number(in.c) == ir::NONE) return std::nullopt;
				step.action = in.op == Op::AddF64 ? Action::Add : in.op == Op::SubF64 ? Action::Subtract :
						in.op == Op::MulF64 ? Action::Multiply : Action::Divide;
				step.left = number(in.b);
				step.right = number(in.c);
				break;
			default: return std::nullopt;
		}
		values[in.a] = { static_cast<uint32_t>(plan.steps_.size()), nullptr };
		plan.steps_.push_back(step);
	}
	if (!stored) return std::nullopt;
	return plan;
}

void ParallelNumbers::run(uint32_t p_begin, uint32_t p_end, uint32_t p_origin) const {
	constexpr uint32_t WIDTH = 64;
	std::vector<std::array<double, WIDTH>> lanes(steps_.size());
	for (uint32_t start = p_begin; start < p_end;) {
		const uint32_t count = std::min(p_end - start, WIDTH);
		for (size_t index = 0; index < steps_.size(); ++index) {
			const auto &step = steps_[index];
			auto &out = lanes[index];
			const auto &a = lanes[step.left];
			const auto &b = lanes[step.right];
			switch (step.action) {
				case Action::Index: for (uint32_t i = 0; i < count; ++i) out[i] = p_origin + start + i; break;
				case Action::Constant: std::fill_n(out.begin(), count, step.constant); break;
				case Action::Read: for (uint32_t i = 0; i < count; ++i) out[i] = step.places[start + i].d; break;
				case Action::Store: for (uint32_t i = 0; i < count; ++i) step.places[start + i].d = a[i]; break;
				case Action::Add: for (uint32_t i = 0; i < count; ++i) out[i] = a[i] + b[i]; break;
				case Action::Subtract: for (uint32_t i = 0; i < count; ++i) out[i] = a[i] - b[i]; break;
				case Action::Multiply: for (uint32_t i = 0; i < count; ++i) out[i] = a[i] * b[i]; break;
				case Action::Divide: for (uint32_t i = 0; i < count; ++i) out[i] = a[i] / b[i]; break;
				case Action::Negate: for (uint32_t i = 0; i < count; ++i) out[i] = -a[i]; break;
			}
		}
		start += count;
	}
}

} // namespace kas3::vm
