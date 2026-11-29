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

} // namespace ir
} // namespace kas3
