#include "web_debug_editor.h"

#if !defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && !defined(KAS3_RUNTIME_ONLY)
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/item_list.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/timer.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace godot;

void AS3WebWorkerPanel::start(const Ref<EditorDebuggerSession> &p_session) {
	session_ = p_session;
	auto *toolbar = memnew(HBoxContainer);
	add_child(toolbar);
	threads_ = memnew(OptionButton);
	threads_->set_name("Workers");
	toolbar->add_child(threads_);
	threads_->connect("item_selected", callable_mp(this, &AS3WebWorkerPanel::select_worker));
	for (const char *mode : { "pause", "continue", "into", "over", "out" }) {
		auto *button = memnew(Button);
		String text(mode);
		button->set_text(text == "pause" || text == "continue" ? text.capitalize() : "Step " + text.capitalize());
		button->connect("pressed", callable_mp(this, &AS3WebWorkerPanel::action).bind(text));
		actions_[text] = button;
		toolbar->add_child(button);
	}
	auto *detail = memnew(HBoxContainer);
	add_child(detail);
	detail->set_v_size_flags(Control::SIZE_EXPAND_FILL);
	frames_ = memnew(ItemList);
	values_ = memnew(ItemList);
	frames_->set_name("Stack");
	values_->set_name("Variables");
	for (auto *list : { frames_, values_ }) {
		detail->add_child(list);
		list->set_h_size_flags(Control::SIZE_EXPAND_FILL);
	}
	frames_->connect("item_selected", callable_mp(this, &AS3WebWorkerPanel::select_frame));
	auto *timer = memnew(Timer);
	add_child(timer);
	timer->connect("timeout", callable_mp(this, &AS3WebWorkerPanel::tick));
	timer->start(2.0);
	render(false);
}

void AS3WebWorkerPanel::receive(const Dictionary &p_event) {
	const String kind = p_event.get("kind", "");
	const String id = p_event.get("worker", "");
	if (id.is_empty()) return;
	Dictionary state = workers_.get(id, Dictionary());
	bool open = false;
	if (kind == "ready") {
		if (workers_.has(id)) return;
		state["backend"] = p_event.get("backend", "Web");
		state["stop"] = 0;
		workers_[id] = state;
		if (selected_.is_empty()) selected_ = id;
	} else if (!workers_.has(id)) {
		return;
	} else if (kind == "stopped") {
		int64_t stop = p_event.get("stop", 0);
		if (stop <= int64_t(state.get("stop", 0))) return;
		state["stop"] = stop;
		state["snapshot"] = p_event;
		Dictionary selected = workers_.get(selected_, Dictionary());
		if (!selected.has("snapshot")) selected_ = id;
		open = id == selected_;
	} else if (kind == "continued") {
		if (p_event.get("stop", -1) != state.get("stop", 0)) return;
		state.erase("snapshot");
	} else if (kind == "exited") {
		workers_.erase(id);
		if (id == selected_) selected_ = workers_.is_empty() ? String() : String(workers_.keys()[0]);
	} else {
		return;
	}
	render(open);
}

void AS3WebWorkerPanel::render(bool p_open) {
	threads_->clear();
	const Array ids = workers_.keys();
	for (int i = 0; i < ids.size(); ++i) {
		String id = ids[i];
		Dictionary state = workers_[id];
		String label = "Worker " + id + " (" + String(state["backend"]) + ")";
		if (state.has("snapshot")) {
			const Dictionary snapshot = state["snapshot"];
			label += ", " + String(snapshot.get("reason", "paused")) + ", request " + String::num_int64(snapshot.get("request", 0));
		}
		threads_->add_item(label);
		threads_->set_item_metadata(i, id);
		if (id == selected_) threads_->select(i);
	}
	const Dictionary state = workers_.get(selected_, Dictionary());
	const bool stopped = state.has("snapshot");
	for (auto &entry : actions_) entry.second->set_disabled(selected_.is_empty() || (entry.first == "pause" ? stopped : !stopped));
	const auto selection = frames_->get_selected_items();
	int index = !p_open && !selection.is_empty() ? selection[0] : 0;
	frames_->clear();
	values_->clear();
	const Array stack = Dictionary(state.get("snapshot", Dictionary())).get("frames", Array());
	for (int i = 0; i < stack.size(); ++i) {
		Dictionary frame = stack[i];
		String label = String(frame.get("function", "?")) + "  " + String(frame.get("source", "")).get_file();
		frames_->add_item(label + ":" + String::num_int64(frame.get("line", 0)));
		frames_->set_item_metadata(i, frame);
	}
	if (stack.size()) {
		if (index >= stack.size()) index = 0;
		frames_->select(index);
		show_frame(index, p_open);
	}
}

void AS3WebWorkerPanel::select_worker(int64_t p_index) {
	selected_ = threads_->get_item_metadata(p_index);
	render(true);
}

void AS3WebWorkerPanel::select_frame(int64_t p_index) {
	show_frame(p_index, true);
}

void AS3WebWorkerPanel::show_frame(int64_t p_index, bool p_open) {
	const Dictionary frame = frames_->get_item_metadata(p_index);
	values_->clear();
	for (const char *key : { "locals", "members" }) {
		const Dictionary vars = frame.get(key, Dictionary());
		for (const Variant &name : vars.keys()) {
			String label = String(key) == "members" ? "this." : "";
			values_->add_item(label + String(name) + " = " + vars[name].stringify());
		}
	}
	const String path = String(frame.get("source", "")).simplify_path();
	if (p_open && path.begins_with("res://") && path.get_extension().to_lower() == "as") {
		Ref<Script> script = ResourceLoader::get_singleton()->load(path);
		if (script.is_valid()) EditorInterface::get_singleton()->edit_script(script, frame.get("line", 1));
	}
}

void AS3WebWorkerPanel::action(const String &p_mode) {
	// A user may edit a gutter breakpoint and immediately resume from this panel.
	sync_breakpoints();
	const Dictionary state = workers_.get(selected_, Dictionary());
	Dictionary command;
	command["worker"] = selected_;
	if (p_mode == "pause" && !selected_.is_empty() && !state.has("snapshot")) {
		send("pause", command);
	} else if (state.has("snapshot")) {
		command["mode"] = p_mode;
		command["stop"] = state["stop"];
		send("step", command);
	}
}
#endif
