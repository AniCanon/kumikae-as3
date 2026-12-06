#include "script_editor.h"
#include "language.h"

#if !defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && !defined(KAS3_RUNTIME_ONLY)
#include "names.h"
#include "script.h"
#include "token.h"

#include <godot_cpp/classes/code_edit.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/script_editor.hpp>
#include <godot_cpp/classes/script_editor_base.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

namespace {
const kas3::ClassDecl *attached_class(const kas3::Parsed &p_file, std::string_view p_name) {
	if (!p_file.tree || !p_file.tree->package || p_file.diagnostics.has_errors()) return nullptr;
	for (const auto *node : p_file.tree->package->definitions) {
		if (node->kind != kas3::NodeKind::ClassDecl) continue;
		const auto *klass = static_cast<const kas3::ClassDecl *>(node);
		if (p_name.empty() ? (klass->modifiers.bits & kas3::Modifiers::Public) != 0 : klass->name == p_name) return klass;
	}
	return nullptr;
}

int method_line(const kas3::Parsed &p_file, const kas3::ClassDecl &p_class, std::string_view p_name) {
	for (const auto *node : p_class.members) {
		if (node->kind != kas3::NodeKind::FunctionDecl) continue;
		const auto *method = static_cast<const kas3::FunctionDecl *>(node);
		if (method->name == p_name) return p_file.source.position(method->name_offset).line;
	}
	return -1;
}

bool usable_name(const String &p_name) {
	return p_name.is_valid_identifier() && !kas3::is_reserved_word(kas3::keyword_kind(p_name.utf8().get_data()));
}

String parameters(const PackedStringArray &p_args) {
	PackedStringArray names, parameters;
	for (int i = 0; i < p_args.size(); ++i) {
		String name = p_args[i].get_slice(":", 0).strip_edges();
		if (!usable_name(name)) name = "arg" + String::num_int64(i + 1);
		while (names.has(name)) name += "_";
		names.push_back(name);
		parameters.push_back(name + ":*");
	}
	return String(", ").join(parameters);
}
} // namespace

int32_t AS3Language::_find_function(const String &p_name, const String &p_code) const {
	const auto parsed = kas3::parse_file("", p_code.utf8().get_data());
	const auto *klass = attached_class(*parsed, {});
	return klass ? method_line(*parsed, *klass, p_name.utf8().get_data()) : -1;
}

// Godot's make_function appends after the file's last brace. Handle the same connection request
// in the open AS3 buffer so the new method belongs to the attached class and is one undoable edit.
void AS3ScriptEditor::add_callback(Object *p_object, const String &p_name, const PackedStringArray &p_args) {
	if (!p_object) return;
	const Ref<AS3Script> script = p_object->get_script();
	if (script.is_null()) return;
	EditorInterface *editor = EditorInterface::get_singleton();
	editor->edit_script(script);
	ScriptEditor *scripts = editor->get_script_editor();
	if (scripts->get_current_script() != script || !scripts->get_current_editor()) return;
	auto *code = Object::cast_to<CodeEdit>(scripts->get_current_editor()->get_base_editor());
	if (!code) return;
	const String path = script->get_path();
	const auto parsed = kas3::parse_file(path.utf8().get_data(), code->get_text().utf8().get_data());
	const auto *klass = attached_class(*parsed, path.get_file().get_basename().utf8().get_data());
	if (!klass || !usable_name(p_name)) {
		UtilityFunctions::push_error("Cannot add an AS3 signal handler: check the class syntax and method name.");
		return;
	}
	const int existing = method_line(*parsed, *klass, p_name.utf8().get_data());
	if (existing > 0) {
		code->set_caret_line(existing - 1);
		return;
	}
	if (script->_has_method(p_name)) return;
	const auto end = parsed->source.position(klass->end - 1);
	const String line = code->get_line(end.line - 1);
	const int column = String::utf8(parsed->source.line_text(end.line).data(), end.column - 1).length();
	if (line.substr(column, 1) != "}") return;
	const String indent = line.left(line.length() - line.lstrip(" \t").length());
	const String step = code->is_indent_using_spaces() ? String(" ").repeat(code->get_indent_size()) : String("\t");
	const bool own_line = line.left(column).strip_edges().is_empty();
	const String method = (own_line ? String() : String("\n")) + indent + step + "public function " + p_name + "(" + parameters(p_args) +
			"):void {\n" + indent + step + "}\n" + (own_line ? String() : indent);
	code->insert_text(method, end.line - 1, own_line ? 0 : column);
	code->set_caret_line(end.line - (own_line ? 1 : 0));
	code->set_caret_column(code->get_line(code->get_caret_line()).length());
	script->_set_source_code(code->get_text());
	if (ResourceSaver::get_singleton()->save(script) == OK) code->tag_saved_version();
	else UtilityFunctions::push_error("Could not save AS3 signal handler in " + path);
}
#else
int32_t AS3Language::_find_function(const godot::String &, const godot::String &) const { return -1; }
#endif
