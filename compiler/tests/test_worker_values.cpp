// Distinct heaps share bytes only. Repeated references and cycles keep their AS3 identity in the copy.
#include "check.h"
#include "interpreter.h"
#include "worker_values.h"

using namespace kas3;

int main() {
	ir::Module module;
	ir::Class message;
	message.name = "Message";
	ir::Field next;
	next.name = "next";
	next.kind = ir::Kind::Obj;
	message.fields.push_back(next);
	module.classes.push_back(message);
	vm::StandaloneOutput out;
	vm::Interpreter first(module, out), second(module, out);
	vm::Object *object = vm::new_object(0, 1, first.heap().list_for(0));
	vm::Slot root{};
	root.p = object;
	vm::field(message, object, 0) = first.heap().share(ir::Kind::Obj, root);
	vm::WorkerBytes bytes;
	CHECK(vm::write_worker_value(module, ir::Kind::Obj, root, bytes));
	vm::Slot copy{};
	CHECK(vm::read_worker_value(second.heap(), ir::Kind::Obj, bytes, copy));
	CHECK(copy.p && copy.p != object);
	if (copy.p) {
		CHECK(vm::field(message, static_cast<vm::Object *>(copy.p), 0).p == copy.p);
		second.discard(ir::Kind::Obj, copy);
	}
	bytes.pop_back();
	CHECK(!vm::read_worker_value(second.heap(), ir::Kind::Obj, bytes, copy));
	CHECK(!vm::write_worker_value(module, ir::Kind::Ref, root, bytes));
	first.discard(ir::Kind::Obj, root);
	return check::finish();
}
