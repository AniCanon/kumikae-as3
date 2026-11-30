#pragma once

#include "worker_debugger.h"

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>

#include <vector>

namespace kas3 {

struct WorkerFrame {
	godot::String source;
	godot::String function;
	int32_t line;
	godot::Dictionary locals;
	godot::Dictionary members;
};

struct WorkerInspector final : WorkerStopView {
	std::vector<WorkerFrame> frames;
	godot::Dictionary globals;
	bool stepping = false;
	std::function<godot::Dictionary(const godot::Dictionary &)> inspect;
	std::optional<int> show() override;
	godot::String value(int32_t p_level, const godot::String &p_expr) const;
	const WorkerFrame *frame(int32_t p_level) const;
	static const WorkerInspector *visible();
};

bool source_break_open();
bool source_break_available();
std::optional<int> source_break();

} // namespace kas3
