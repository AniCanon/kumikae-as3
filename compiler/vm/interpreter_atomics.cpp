#include "atomic_cell.h"
#include "interpreter.h"

namespace kas3 {
namespace vm {

void Interpreter::atomic_op(const ir::Function &p_function, const ir::Instruction &p_in) {
	Slot *r = stack_.data() + frames_.back().base;
	if (p_in.op == ir::Op::AtomicNew) {
		if (p_in.b != heap_.atomic_class) {
			raise(module_.type_error_class, "AtomicInt requires an atomic cell.");
			return;
		}
		Object *object = new_atomic(p_in.b, std::make_shared<std::atomic<int32_t>>(r[p_in.c].i));
		if (!object) out_of_memory();
		else assign(ir::Kind::Obj, r[p_in.a], object);
		return;
	}
	const uint32_t receiver = p_in.op == ir::Op::AtomicStore ? p_in.a : p_in.b;
	auto *object = static_cast<Object *>(r[receiver].p);
	if (!object || object->klass != heap_.atomic_class || !atomic_cell(object)) {
		raise(module_.type_error_class, "The receiver is not an initialized AtomicInt.");
		return;
	}
	auto &cell = **atomic_cell(object);
	switch (p_in.op) {
		case ir::Op::AtomicLoad:
			r[p_in.a].i = cell.load();
			break;
		case ir::Op::AtomicStore:
			cell.store(r[p_in.b].i);
			break;
		case ir::Op::AtomicAdd:
			r[p_in.a].i = cell.fetch_add(r[p_in.c].i);
			break;
		default: {
			const auto &args = p_function.argument_lists[p_in.c];
			int32_t previous = r[args[0]].i;
			cell.compare_exchange_strong(previous, r[args[1]].i);
			r[p_in.a].i = previous;
			break;
		}
	}
}

} // namespace vm
} // namespace kas3
