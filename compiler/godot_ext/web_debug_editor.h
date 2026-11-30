// Web workers pause independently of Godot's game thread.
#pragma once

#if !defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && !defined(KAS3_RUNTIME_ONLY)
#include <godot_cpp/classes/editor_debugger_plugin.hpp>
#include <godot_cpp/classes/editor_debugger_session.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <map>

namespace godot {
class Button;
class ItemList;
class OptionButton;
}

class AS3WebWorkerPanel : public godot::VBoxContainer {
	GDCLASS(AS3WebWorkerPanel, godot::VBoxContainer)
	godot::Ref<godot::EditorDebuggerSession> session_;
	godot::Dictionary workers_;
	godot::String selected_;
	godot::Array breakpoints_;
	godot::OptionButton *threads_ = nullptr;
	godot::ItemList *frames_ = nullptr, *values_ = nullptr;
	std::map<godot::String, godot::Button *> actions_;
	void render(bool p_open);
	void select_worker(int64_t p_index);
	void select_frame(int64_t p_index);
	void show_frame(int64_t p_index, bool p_open);
	void action(const godot::String &p_mode);
	void tick();

protected:
	static void _bind_methods() {}

public:
	void start(const godot::Ref<godot::EditorDebuggerSession> &p_session);
	void sync_breakpoints(bool p_force = false);
	void receive(const godot::Dictionary &p_event);
	void send(const godot::String &p_kind, godot::Dictionary p_packet = {});
};

class AS3WebDebugger : public godot::EditorDebuggerPlugin {
	GDCLASS(AS3WebDebugger, godot::EditorDebuggerPlugin)
	std::map<int, AS3WebWorkerPanel *> panels_;
	void stopped(int p_id);
	void refresh();

protected:
	static void _bind_methods() {}

public:
	bool _has_capture(const godot::String &p_capture) const override;
	bool _capture(const godot::String &p_message, const godot::Array &p_data, int32_t p_id) override;
	void _breakpoint_set_in_tree(const godot::Ref<godot::Script> &p_script, int32_t p_line, bool p_enabled) override;
	void _breakpoints_cleared_in_tree() override;
	void detach();
};
#endif
