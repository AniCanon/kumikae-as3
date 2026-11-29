#include "reload.h"

namespace kas3::vm {

using ir::Kind;

namespace {

bool library_container(const ir::Class &p_class) {
	return (p_class.element != Kind::Void || p_class.table) && p_class.fields.empty() && p_class.methods.empty() &&
			p_class.base == ir::NONE && p_class.constructor == ir::NONE;
}

uint32_t keep_engine_type(const ir::EngineName &p_type, ir::Module &p_new) {
	for (uint32_t i = 0; i < p_new.engine_names.size(); ++i) {
		if (p_new.engine_names[i].key == p_type.key) {
			return i;
		}
	}
	p_new.engine_names.push_back(p_type);
	return static_cast<uint32_t>(p_new.engine_names.size() - 1);
}

// Keep the compiler's terminal entry points when the last source producer of a nominal type was
// removed. A closed Stream still needs the two fulfilled Task types made by its advance/close stubs.
using ClassNames = std::unordered_map<std::string, uint32_t>;
uint32_t keep_protocol(const ir::Module &p_old, uint32_t p_index, ir::Module &r_new, ClassNames &r_names) {
	const auto &before = p_old.classes[p_index];
	if (auto existing = r_names.find(before.name); existing != r_names.end()) return existing->second;
	const uint32_t index = static_cast<uint32_t>(r_new.classes.size());
	r_names.emplace(before.name, index);
	r_new.classes.emplace_back();
	ir::Class base;
	base.name = before.name;
	base.fields = before.fields;
	for (auto &field : base.fields) {
		if (field.klass == ir::NONE) continue;
		const auto &name = p_old.classes[field.klass].name;
		auto target = r_names.find(name);
		field.klass = target != r_names.end() ? target->second : ir::NONE;
	}
	for (uint32_t old_method : before.methods) {
		auto method = p_old.functions[old_method];
		method.owner = index;
		method.file = r_new.files.empty() ? ir::NONE : 0;
		for (auto &in : method.code) {
			if (in.op == ir::Op::New) in.b = keep_protocol(p_old, in.b, r_new, r_names);
		}
		base.methods.push_back(static_cast<uint32_t>(r_new.functions.size()));
		r_new.functions.push_back(std::move(method));
	}
	r_new.classes[index] = std::move(base);
	return index;
}

} // namespace

bool Reload::keep_containers(const ir::Module &p_old, const std::vector<uint8_t> &p_live, ir::Module *r_new) {
	std::unordered_map<std::string, uint32_t> named;
	for (uint32_t i = 0; i < r_new->classes.size(); ++i) {
		named.emplace(r_new->classes[i].name, i);
	}
	const size_t initial = named.size();
	for (uint32_t i = 0; i < p_live.size() && i < p_old.classes.size(); ++i) {
		const auto &type = p_old.classes[i];
		if (!p_live[i] || type.base != ir::NONE || named.count(type.name)) continue;
		if (type.name == "Task" || type.name.find("Task.<") == 0 ||
				type.name.find("Stream.<") == 0 || type.name.find("Sequence.<") == 0) {
			keep_protocol(p_old, i, *r_new, named);
		}
	}
	std::vector<uint8_t> needed(p_old.classes.size());
	std::vector<uint32_t> pending;
	for (uint32_t i = 0; i < p_live.size() && i < needed.size(); ++i) {
		// An empty nested collection still checks the type of a future write.
		uint32_t id = i;
		while (p_live[i] && id < needed.size() && !needed[id] && library_container(p_old.classes[id])) {
			needed[id] = 1;
			pending.push_back(id);
			const ir::Class &klass = p_old.classes[id];
			id = klass.element == Kind::Obj ? klass.element_check : ir::NONE;
		}
	}
	size_t previous;
	do {
		previous = named.size();
		for (uint32_t id : pending) {
			const ir::Class &klass = p_old.classes[id];
			if (named.count(klass.name)) {
				continue;
			}
			uint32_t check = klass.element_check;
			if (klass.element == Kind::Obj && check != ir::NONE) {
				const auto target = named.find(p_old.classes[check].name);
				if (target == named.end()) {
					continue; // A missing script class cannot be recreated. A nested container may be added this round.
				}
				check = target->second;
			} else if (ir::is_engine(klass.element) && check != ir::NONE) {
				check = keep_engine_type(p_old.engine_names[check], *r_new);
			}
			const uint32_t index = static_cast<uint32_t>(r_new->classes.size());
			named.emplace(klass.name, index);
			r_new->classes.push_back(klass);
			r_new->classes.back().element_check = check;
			uint32_t *known = klass.array ? &r_new->array_class : klass.dictionary ? &r_new->dictionary_class
					: klass.table ? &r_new->object_class : nullptr;
			if (known && *known == ir::NONE) {
				*known = index;
			}
		}
	} while (named.size() != previous);
	return named.size() != initial;
}

} // namespace kas3::vm
