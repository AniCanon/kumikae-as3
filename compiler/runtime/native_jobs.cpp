// A job runs generated code only if all reachable instructions can use a private context and heap.
#include "native_host.h"

#include <algorithm>

namespace kas3::rt {
namespace {

using ir::Kind;
using ir::Op;

bool local_instruction(Op p_op) {
	switch (p_op) {
		case Op::Stmt: case Op::Move: case Op::Return: case Op::ReturnVoid:
		case Op::ConstI32: case Op::ConstU32: case Op::ConstF64: case Op::ConstI64:
		case Op::ConstStr: case Op::ConstBool: case Op::ConstNull: case Op::AnyConst:
		case Op::I32ToF64: case Op::U32ToF64: case Op::BoolToF64: case Op::StrToF64:
		case Op::F64ToI32: case Op::F64ToU32: case Op::U32ToI32: case Op::I32ToU32:
		case Op::I32ToBool: case Op::U32ToBool: case Op::F64ToBool: case Op::StrToBool: case Op::ObjToBool:
		case Op::I32ToStr: case Op::U32ToStr: case Op::F64ToStr: case Op::BoolToStr: case Op::StrToStr:
		case Op::AddF64: case Op::SubF64: case Op::MulF64: case Op::DivF64: case Op::ModF64: case Op::NegF64:
		case Op::BitAnd: case Op::BitOr: case Op::BitXor: case Op::Shl: case Op::Shr: case Op::UShr: case Op::BitNot:
		case Op::LtF64: case Op::LeF64: case Op::EqF64: case Op::LtStr: case Op::LeStr: case Op::EqStr:
		case Op::EqBool: case Op::EqRef: case Op::Not: case Op::Concat: case Op::StrLength:
		case Op::MathUnary: case Op::Atan2: case Op::Pow: case Op::MinF64: case Op::MaxF64: case Op::Random:
		case Op::Jump: case Op::JumpIf: case Op::JumpIfNot: case Op::GetField: case Op::SetField:
		case Op::NullCheck: case Op::AnyNullCheck: case Op::ArgMissing:
		case Op::VecNew: case Op::VecLength: case Op::VecSetLength: case Op::VecFixed: case Op::VecSetFixed:
		case Op::IsClass: case Op::AsClass: case Op::ToAny: case Op::Throw: case Op::Rethrow: case Op::ErrorStack:
		case Op::AddI64: case Op::SubI64: case Op::MulI64: case Op::ModI64: case Op::NegI64:
		case Op::BitAndI64: case Op::BitOrI64: case Op::BitXorI64: case Op::BitNotI64: case Op::ShlI64: case Op::ShrI64: case Op::UShrI64:
		case Op::LtI64: case Op::LeI64: case Op::EqI64: case Op::CmpI64F64: case Op::CmpI64Str:
		case Op::I32ToI64: case Op::U32ToI64: case Op::I64ToBool: case Op::I64ToStr:
		case Op::I64ToI32: case Op::I64ToU32: case Op::I64ToF64: case Op::F64ToI64:
		case Op::I64WrapI32: case Op::I64WrapU32: case Op::I64RoundF64: case Op::F64ClampI64: case Op::StrToI64: case Op::StrToI64Checked:
		case Op::F64ToF32: case Op::F32ToF64: case Op::AddF32: case Op::SubF32: case Op::MulF32: case Op::DivF32: case Op::ModF32: case Op::I64ToF32:
		case Op::U32ToU8: case Op::U8ToU32: case Op::I32ToU8: case Op::U8ToI32:
		case Op::AtomicNew: case Op::AtomicLoad: case Op::AtomicStore: case Op::AtomicAdd: case Op::AtomicCompare:
		case Op::TaskWorkers: case Op::WorkerSupports: return true;
		default: return false;
	}
}

bool eligible(const ir::Module &p_module, uint32_t p_root) {
	std::vector<uint8_t> visited(p_module.functions.size());
	std::vector<uint32_t> pending{ p_root };
	while (!pending.empty()) {
		const uint32_t index = pending.back();
		pending.pop_back();
		if (index >= visited.size()) return false;
		if (visited[index]) continue;
		visited[index] = true;
		const auto &fn = p_module.functions[index];
		if (std::any_of(fn.registers.begin(), fn.registers.end(), ir::is_engine)) return false;
		for (const auto &in : fn.code) {
			switch (in.op) {
				case Op::Call: pending.push_back(in.b); break;
				case Op::InitClass:
					for (auto k = in.a; k != ir::NONE; k = p_module.classes[k].base) {
						if (k >= p_module.classes.size() || !p_module.classes[k].native_base.empty()) return false;
						if (p_module.classes[k].static_init != ir::NONE) pending.push_back(p_module.classes[k].static_init);
					}
					break;
				case Op::GetGlobal: case Op::SetGlobal: {
					const auto g = in.op == Op::GetGlobal ? in.b : in.a;
					if (g >= p_module.globals.size() || !p_module.globals[g].worker_constant()) return false;
					break;
				}
				case Op::New:
					if (in.b >= p_module.classes.size() || !p_module.classes[in.b].native_base.empty()) return false;
					break;
				case Op::VecGet: case Op::VecSet:
					if (ir::is_held(fn.registers[in.op == Op::VecGet ? in.c : in.b]) ||
							(in.op == Op::VecSet && fn.registers[in.c] == Kind::Any)) return false;
					break;
				default:
					if (!local_instruction(in.op)) return false; // Unknown and dynamic instructions retain interpreter checks.
					break;
			}
		}
	}
	return true;
}

class Job final : public vm::NativeJob {
	Host host_;

public:
	bool ready;
	Job(const Program &p_program, const ir::Module &p_module, const vm::Host &p_services, uint32_t p_timeout, const std::atomic<bool> *p_shutdown) :
			host_(p_program, Embedder{ p_services.output, p_services.handles, p_services.source, p_services.clock, &p_module }) {
		host_.interpreter->set_time_limit(p_timeout);
		ready = host_.interpreter->start_isolated(p_shutdown);
		host_.limit.set_worker(p_timeout, p_shutdown);
	}
	vm::Interpreter &machine() override { return *host_.interpreter; }
};

std::unique_ptr<vm::NativeJob> open_job(const void *p_program, const ir::Module &p_module, const vm::Host &p_host,
		uint32_t p_timeout, const std::atomic<bool> *p_shutdown) {
	auto job = std::make_unique<Job>(*static_cast<const Program *>(p_program), p_module, p_host, p_timeout, p_shutdown);
	return job->ready ? std::move(job) : nullptr;
}

} // namespace

vm::WorkerCode Host::worker_code(uint32_t p_function) {
	const auto &source = interpreter->worker_module();
	if (!program.worker_module.size || p_function >= source.functions.size()) return {};
	auto [at, fresh] = native_jobs.try_emplace(p_function, false);
	if (fresh) at->second = eligible(source, p_function);
	return at->second ? vm::WorkerCode{ &program, open_job } : vm::WorkerCode{};
}

} // namespace kas3::rt
