#include "web_debug_editor.h"

#if !defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && !defined(KAS3_RUNTIME_ONLY)
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/script_editor.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace godot;

bool AS3WebDebugger::_has_capture(const String &p_capture) const {
	return p_capture == "kas3_web";
}

bool AS3WebDebugger::_capture(const String &p_message, const Array &p_data, int32_t p_id) {
	if (!p_message.begins_with("kas3_web:") || p_data.size() != 1 || p_data[0].get_type() != Variant::DICTIONARY) return false;
	Dictionary event = p_data[0];
	const String kind = event.get("kind", "");
	if (p_message != "kas3_web:" + kind) return false;
	if (kind == "hello") {
		if (!panels_.count(p_id)) {
			auto session = get_session(p_id);
			if (session.is_null() || !session->is_active()) return false;
			auto *panel = memnew(AS3WebWorkerPanel);
			panels_[p_id] = panel;
			panel->set_name("Web Workers");
			session->add_session_tab(panel);
			session->connect("stopped", callable_mp(this, &AS3WebDebugger::stopped).bind(p_id), Object::CONNECT_ONE_SHOT);
			panel->start(session);
		}
		panels_[p_id]->sync_breakpoints(true);
	} else if (panels_.count(p_id)) {
		panels_[p_id]->receive(event);
	}
	return true;
}

void AS3WebDebugger::stopped(int p_id) {
	auto it = panels_.find(p_id);
	if (it == panels_.end()) return;
	get_session(p_id)->remove_session_tab(it->second);
	it->second->queue_free();
	panels_.erase(it);
}

void AS3WebDebugger::detach() {
	while (!panels_.empty()) {
		auto entry = *panels_.begin();
		entry.second->send("disconnect");
		stopped(entry.first);
	}
}

void AS3WebDebugger::refresh() {
	for (auto &entry : panels_) entry.second->sync_breakpoints();
}

void AS3WebDebugger::_breakpoint_set_in_tree(const Ref<Script> &, int32_t, bool) {
	if (!panels_.empty()) callable_mp(this, &AS3WebDebugger::refresh).call_deferred();
}

void AS3WebDebugger::_breakpoints_cleared_in_tree() {
	if (!panels_.empty()) callable_mp(this, &AS3WebDebugger::refresh).call_deferred();
}

void AS3WebWorkerPanel::send(const String &p_kind, Dictionary p_packet) {
	if (session_.is_null() || !session_->is_active()) return;
	p_packet["kind"] = p_kind;
	Array data;
	data.push_back(p_packet);
	session_->send_message("kas3_web:" + p_kind, data);
}

void AS3WebWorkerPanel::sync_breakpoints(bool p_force) {
	Array points;
	for (const String &point : EditorInterface::get_singleton()->get_script_editor()->get_breakpoints()) {
		int64_t colon = point.rfind(":");
		if (colon < 0) continue;
		const String source = point.left(colon);
		if (!source.begins_with("res://") || source.get_extension().to_lower() != "as") continue;
		Dictionary bp;
		bp["source"] = source;
		bp["line"] = point.substr(colon + 1).to_int();
		points.push_back(bp);
	}
	if (!p_force && points == breakpoints_) return;
	breakpoints_ = points;
	Dictionary packet;
	packet["breakpoints"] = points;
	send("breakpoints", packet);
}

void AS3WebWorkerPanel::tick() {
	sync_breakpoints();
	send("ping");
}
#endif
