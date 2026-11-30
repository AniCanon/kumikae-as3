#include "debug_capture.h"
#include "debug_environment.h"
#include "fields.h"

namespace kas3::vm {
namespace {
Object *environment(const Interpreter &p_vm, size_t p_frame, const char *p_marker) {
	Slot slot{};
	ir::Kind kind;
	return p_vm.local_at(p_frame, p_marker, &slot, &kind) && kind == ir::Kind::Obj ? static_cast<Object *>(slot.p) : nullptr;
}

// Captured slots live in the environment owned by this activation, or in an enclosing activation.
// A named register in this activation shadows the whole enclosing chain even when it is uncaptured.
template <typename Visit>
void environments(const Interpreter &p_vm, size_t p_frame, bool p_own, const Visit &p_visit) {
	auto *obj = environment(p_vm, p_frame, p_own ? ir::DEBUG_OWN_ENVIRONMENT : ir::DEBUG_OUTER_ENVIRONMENT);
	for (size_t depth = 0; obj && depth < p_vm.module().classes.size(); ++depth) {
		const auto &klass = p_vm.module().classes[obj->klass];
		if (klass.fields.empty() || klass.fields[0].name != "$outer" || klass.fields[0].kind != ir::Kind::Obj) return;
		if (!p_visit(obj, klass) || p_own) return;
		obj = static_cast<Object *>(field(klass, obj, 0).p);
	}
}
} // namespace

std::optional<CapturedLocal> debug_capture(const Interpreter &p_vm, size_t p_frame, std::string_view p_name, bool p_declared) {
	if (p_name.empty() || p_name.front() == '$' || p_name == "this") return {};
	std::optional<CapturedLocal> result;
	environments(p_vm, p_frame, p_declared, [&](Object *obj, const ir::Class &klass) {
		const auto at = klass.field(p_name);
		if (at) result = CapturedLocal{ obj, *at };
		return !at;
	});
	return result;
}

std::vector<std::string> debug_capture_names(const Interpreter &p_vm, size_t p_frame) {
	std::vector<std::string> names;
	environments(p_vm, p_frame, false, [&](Object *, const ir::Class &klass) {
		for (const auto &member : klass.fields) if (!member.name.empty() && member.name.front() != '$') names.push_back(member.name);
		return true;
	});
	return names;
}
} // namespace kas3::vm
