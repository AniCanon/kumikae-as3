// Internal frame class names include a fingerprint for hot reload. Present the original AS3 function to a debugger.
#pragma once

#include <string_view>

namespace kas3 {
namespace ir {

inline bool async_resume(std::string_view name) {
	return name.compare(0, 6, "$task:") == 0 && name.size() >= 7 && name.substr(name.size() - 7) == "/resume";
}

inline std::string_view source_function(std::string_view p_name) {
	bool frame = false;
	for (;;) {
		const auto end = p_name.find(':');
		const auto kind = p_name.substr(0, end);
		if (kind != "$sequence" && kind != "$task" && kind != "$stream") break;
		frame = true;
		p_name.remove_prefix(end + 1);
	}
	return frame ? p_name.substr(0, p_name.find('#')) : p_name;
}

// Fold protocol calls into the AS3 activation they implement. A recursive activation reaches
// a new resume body from user code, so it still contributes its own stack entry.
class SourceStack {
	std::string_view inner_;

public:
	static bool shows_above(std::string_view p_inner, std::string_view p_name) {
		const auto source = source_function(p_inner);
		if (source == p_inner || source != source_function(p_name)) return true;
		const auto inner_slash = p_inner.rfind('/');
		// A public factory can execute source code. Calling its own /start is a recursive
		// source call, whereas calling its own /resume continues the current activation.
		if (p_name == source) return p_inner.substr(inner_slash + 1) == "start";
		const auto slash = p_name.rfind('/');
		const auto suffix = p_name.substr(slash + 1);
		if (suffix == "start" && async_resume(p_inner) && p_inner.substr(0, inner_slash) == p_name.substr(0, slash)) return false;
		return suffix != "advance" && suffix != "close" && suffix != "step";
	}
	bool shows(std::string_view p_name) {
		const bool visible = shows_above(inner_, p_name);
		inner_ = p_name;
		return visible;
	}
};

} // namespace ir
} // namespace kas3
