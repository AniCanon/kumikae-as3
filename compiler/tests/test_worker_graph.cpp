// A job relinquishes exactly one complete mutable graph. Exercise identity, cycles, cleanup, and host layout refusal.
#include "check.h"
#include "held.h"
#include "interpreter.h"
#include "worker_graph.h"

using namespace kas3;

int main() {
	ir::Module module;
	ir::Class node;
	node.name = "Packet";
	node.fields = { { "next", ir::Kind::Obj, 0 }, { "alias", ir::Kind::Obj, 0 }, { "label", ir::Kind::Str } };
	ir::Class numbers;
	numbers.name = "Vector.<Number>";
	numbers.element = ir::Kind::F64;
	ir::Class table;
	table.name = "Object";
	table.table = true;
	module.classes = { node, numbers, table };
	module.object_class = 2;
	vm::StandaloneOutput output;
	vm::Interpreter sender(module, output), receiver(module, output);
	const size_t before = vm::live_objects();
	auto *root = vm::new_object(0, 3, sender.heap().list_for(0));
	auto *nested = vm::new_object(0, 3, sender.heap().list_for(0));
	vm::field(node, root, 0).p = nested;
	vm::retain(nested);
	vm::field(node, root, 1).p = nested;
	vm::retain(root);
	vm::field(node, nested, 0).p = root;
	vm::Str *literal = vm::new_string("worker");
	vm::retain(literal);
	vm::field(node, root, 2).p = literal;
	vm::retain(nested);
	CHECK(!vm::WorkerGraph::take(sender.heap(), root, true));
	sender.release_object(nested);
	CHECK(!vm::WorkerGraph::take(sender.heap(), root, false));
	auto graph = vm::WorkerGraph::take(sender.heap(), root, true);
	CHECK(graph != nullptr);
	if (!graph) return check::finish();
	CHECK(root->gc_next == nullptr && nested->gc_next == nullptr);
	CHECK_EQ(vm::live_objects(), before);
	vm::Slot result{};
	CHECK(graph->adopt(receiver.heap(), 0, result));
	CHECK_EQ(result.p, static_cast<void *>(root));
	CHECK(vm::field(node, root, 2).p != literal && literal->references == 1);
	CHECK_EQ(static_cast<vm::Str *>(vm::field(node, root, 2).p)->view(), std::string_view("worker"));
	CHECK(vm::field(node, root, 0).p == nested && vm::field(node, root, 1).p == nested && vm::field(node, nested, 0).p == root);
	CHECK(root->gc_next && nested->gc_next);
	CHECK(!graph->adopt(receiver.heap(), 0, result));
	receiver.release_object(root);
	receiver.heap().collector.collect();
	CHECK_EQ(vm::live_objects(), before);
	auto *large = vm::new_vector_of(numbers, 1, 509, false, nullptr);
	void *places = large->places;
	auto vector = vm::WorkerGraph::take(sender.heap(), large, false);
	CHECK(vector && vector->adopt(receiver.heap(), 1, result));
	CHECK(static_cast<vm::Vector *>(result.p)->places == places);
	receiver.release_object(static_cast<vm::Object *>(result.p));
	auto *abandoned = vm::new_object(0, 3, sender.heap().list_for(0));
	vm::retain(abandoned);
	vm::field(node, abandoned, 0).p = abandoned;
	auto discard = vm::WorkerGraph::take(sender.heap(), abandoned, true);
	CHECK(discard != nullptr);
	discard.reset();
	CHECK_EQ(vm::live_objects(), before);
	auto *record = vm::new_table(2, sender.heap().list_for(2));
	vm::retain(literal);
	vm::retain(record);
	vm::entries_of(record)->add(vm::any::string(literal), vm::any::object(record));
	vm::fail_allocations(1);
	CHECK(!vm::WorkerGraph::take(sender.heap(), record, true));
	CHECK_EQ(literal->references, 2u);
	auto table_graph = vm::WorkerGraph::take(sender.heap(), record, false);
	CHECK(table_graph && table_graph->adopt(receiver.heap(), 2, result));
	vm::free_string(literal); // The destination's hash keys must borrow its own string bytes.
	const auto entry = vm::entries_of(record)->find_text("worker");
	CHECK(entry.has_value());
	CHECK(entry && vm::any::pointer(vm::entries_of(record)->value_at(*entry)) == record);
	receiver.release_object(record);
	receiver.heap().collector.collect();
	CHECK_EQ(vm::live_objects(), before);
	return check::finish();
}
