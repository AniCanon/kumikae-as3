// A mailbox selects one private executor for its constructor, initializer chain and every message.
#include "check.h"
#include "interpreter.h"
#include "lower.h"
#include "worker_session.h"
#include "worker_values.h"

using namespace kas3;

namespace {
struct Provider : vm::NativeCode {
	mutable int opened = 0;
	mutable int closed = 0;
	mutable uint32_t timeout = ir::NONE;
	uint32_t denied = ir::NONE;
	uint32_t other_program = ir::NONE;
	struct Private final : vm::NativeJob {
		vm::Interpreter vm;
		const Provider &owner;
		Private(const ir::Module &p_module, const vm::Host &p_host, const Provider &p_owner) :
				vm(p_module, p_host), owner(p_owner) { ++owner.opened; }
		~Private() override { ++owner.closed; }
		vm::Interpreter &machine() override { return vm; }
	};
	static std::unique_ptr<vm::NativeJob> open(const void *p_provider, const ir::Module &p_module, const vm::Host &p_host,
			uint32_t p_timeout, const std::atomic<bool> *p_stop) {
		auto host = std::make_unique<Private>(p_module, p_host, *static_cast<const Provider *>(p_provider));
		host->owner.timeout = p_timeout;
		return host->vm.start_isolated(p_stop) ? std::move(host) : nullptr;
	}
	vm::WorkerCode worker_code(uint32_t p_fn) override {
		if (p_fn == denied) return {};
		return { p_fn == other_program ? nullptr : this, open };
	}
	bool hand_over(vm::NativeError *) override { return false; }
	void clear_globals() override {}
	vm::Slot *global(uint32_t) override { return nullptr; }
	bool statics_given(uint32_t) const override { return false; }
	bool run_native(uint32_t, uint32_t, uint32_t, vm::Slot *, uint32_t, uint32_t, vm::Slot *) override { return false; }
};
} // namespace

int main() {
	Compilation source;
	source.add("Counter.as", R"(package { public class Counter extends Base {
		private var amount:int;
		public function Counter() { amount = 11; }
		public function onMessage(n:int):int { if (n < 0) throw new Error("negative"); return amount += n; }
	} } class Base { public static const bias:int = 3; })");
	source.check();
	ir::Module module;
	CHECK(ir::lower(source, &module));
	if (check::failures()) return check::finish();
	vm::StandaloneOutput output;
	vm::Interpreter owner(module, output);
	Provider provider;
	const auto klass = module.entry_class;
	const auto method = owner.find_method(klass, "onMessage");
	CHECK(method != ir::NONE);
	const auto code = provider.handler_code(module, klass, method);
	CHECK(code.open != nullptr);
	{
		vm::WorkerSession first(module, klass, 1000, nullptr, code);
		CHECK_EQ(provider.timeout, uint32_t(1000));
		vm::WorkerSession second(module, klass, 0, nullptr, code);
		CHECK_EQ(provider.timeout, uint32_t(0));
		CHECK_EQ(provider.opened, 2);
		struct Message { vm::WorkerSession *worker; int input; int output; };
		for (auto message : { Message{ &first, 3, 14 }, { &first, -1, 0 }, { &second, 1, 12 }, { &first, 8, 22 } }) {
			vm::Slot slot{};
			slot.i = message.input;
			vm::WorkerBytes bytes;
			CHECK(vm::write_worker_value(module, ir::Kind::I32, slot, bytes));
			auto reply = message.worker->execute(1, bytes);
			if (message.input < 0) {
				CHECK(reply.error.find("negative") != std::string::npos);
				CHECK(reply.error.find("Counter.as:4") != std::string::npos);
			} else {
				CHECK(reply.error.empty());
				CHECK(vm::read_worker_value(owner.heap(), ir::Kind::I32, reply.value, slot));
				CHECK_EQ(slot.i, message.output);
			}
		}
	}
	CHECK_EQ(provider.closed, 2);
	const auto base = module.classes[klass].base;
	for (auto root : { method, module.classes[klass].constructor, module.classes[base].static_init }) {
		CHECK(root != ir::NONE);
		provider.denied = root;
		CHECK(!provider.handler_code(module, klass, method).open);
	}
	provider.denied = ir::NONE;
	provider.other_program = module.classes[klass].constructor;
	CHECK(!provider.handler_code(module, klass, method).open);
	return check::finish();
}
