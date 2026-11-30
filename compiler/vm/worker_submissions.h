// Owner-side debugger data. Workers never receive references to the submitting program.
#pragma once

#include "source_function.h"
#include "source_line.h"

#include <memory>
#include <unordered_map>

namespace kas3::vm {

template <typename Key>
class WorkerSubmissions {
	struct Site {
		uint32_t function;
		uint32_t position;
		std::shared_ptr<const ir::Module> generation; // An open mailbox can outlive its submitting VM.
	};
	using Sites = std::unordered_map<Key, Site>;
	std::unique_ptr<Sites> sites_;

public:
	void record(Key p_request, uint32_t p_function, uint32_t p_position, std::shared_ptr<const ir::Module> p_generation = {}) {
		if (!sites_) sites_ = std::make_unique<Sites>();
		sites_->emplace(p_request, Site{ p_function, p_position, std::move(p_generation) });
	}

	void finish(Key p_request, const ir::Module &p_current, std::string *r_error = nullptr) {
		if (!sites_) return;
		auto done = sites_->extract(p_request);
		if (!done || !r_error || r_error->empty()) return;
		const auto &site = done.mapped();
		const auto &source = site.generation ? *site.generation : p_current;
		const auto &fn = source.functions[site.function];
		const auto line = ir::source_line(source, fn.file, site.position);
		if (r_error->back() != '\n') *r_error += '\n';
		*r_error += "\tsubmitted at ";
		*r_error += ir::source_function(fn.name);
		*r_error += "()[";
		*r_error += fn.file < source.files.size() ? source.files[fn.file] : "?";
		*r_error += ":" + std::to_string(line) + "]";
	}
};

} // namespace kas3::vm
