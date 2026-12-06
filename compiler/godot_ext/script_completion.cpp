#include "language.h"

#if !defined(IOS_ENABLED) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && !defined(KAS3_RUNTIME_ONLY)
#include "builtins.h"
#include "query.h"
#include "script_editor.h"
#include "sources.h"

#include <godot_cpp/classes/code_edit.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/variant/char_utils.hpp>

#include <algorithm>
#include <atomic>
#include <map>
#include <set>

using namespace godot;
using namespace kas3;

namespace {

std::string utf8(const String &p_text) {
	const CharString bytes = p_text.utf8();
	return std::string(bytes.get_data(), static_cast<size_t>(bytes.length()));
}

using Buffers = std::map<std::string, std::string>;

// ResourceSaver can update a file on a worker. Only the editor thread touches the compilation.
std::atomic<bool> sources_changed{ false };

std::unordered_map<uint64_t, uint64_t> &editor_tabs() {
	static std::unordered_map<uint64_t, uint64_t> tabs;
	return tabs;
}

void strip_byte_order_mark(std::string &r_text) {
	if (r_text.compare(0, BYTE_ORDER_MARK.size(), BYTE_ORDER_MARK) == 0) {
		r_text.erase(0, BYTE_ORDER_MARK.size());
	}
}

struct EditorBuffers {
	Buffers files;
	bool single_caret = false;
};

EditorBuffers open_buffers(const String &p_active, std::string p_text) {
	EditorBuffers buffers;
	buffers.files.emplace(utf8(p_active), std::move(p_text));
	for (const auto &[script_id, editor_id] : editor_tabs()) {
		const auto *script = Object::cast_to<Script>(ObjectDB::get_instance(ObjectID(script_id)));
		const auto *code = Object::cast_to<CodeEdit>(ObjectDB::get_instance(ObjectID(editor_id)));
		if (!script || !code) {
			continue;
		}
		const String path = script->get_path();
		if (path == p_active) {
			buffers.single_caret = code->get_caret_count() == 1 && !code->has_selection();
		} else if (path.begins_with("res://") && code->get_version() != code->get_saved_version()) {
			std::string text = utf8(code->get_text());
			strip_byte_order_mark(text);
			buffers.files.emplace(utf8(path), std::move(text));
		}
	}
	return buffers;
}

class EditorCompletion {
	struct File {
		Unit *unit;
		std::shared_ptr<Parsed> saved;
	};

	std::vector<std::shared_ptr<Parsed>> builtins_;
	std::shared_ptr<Parsed> godot_;
	std::unique_ptr<Compilation> compilation_;
	std::unordered_map<std::string, File> files_;
	std::set<std::string> overlaid_;

	void build(const Buffers &p_buffers) {
		if (!godot_) {
			builtins_ = parse_builtins();
			godot_ = parse_file(GODOT_DECLARATIONS_PATH, godot_declarations());
		}
		forget_sources();
		compilation_ = std::make_unique<Compilation>(builtins_);
		compilation_->add(godot_, true);
		std::vector<std::string> paths;
		collect_scripts("res://", paths, true);
		for (const auto &[path, text] : p_buffers) {
			paths.push_back(path);
		}
		std::sort(paths.begin(), paths.end());
		paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
		for (const std::string &path : paths) {
			auto saved = parse_file(path, utf8(FileAccess::get_file_as_string(String::utf8(path.c_str()))));
			auto parsed = saved;
			const auto buffer = p_buffers.find(path);
			if (buffer != p_buffers.end() && saved->source.text() != buffer->second) {
				parsed = parse_file(path, buffer->second);
				overlaid_.insert(path);
			}
			files_.emplace(path, File{ compilation_->add(std::move(parsed)), std::move(saved) });
		}
		compilation_->prepare();
	}

	void sync(const Buffers &p_buffers) {
		if (sources_changed.exchange(false) || std::any_of(p_buffers.begin(), p_buffers.end(),
				[this](const auto &p_buffer) { return files_.find(p_buffer.first) == files_.end(); })) {
			build(p_buffers);
			return;
		}
		std::vector<std::pair<Unit *, std::shared_ptr<Parsed>>> changes;
		std::set<std::string> overlaid;
		for (const auto &[path, text] : p_buffers) {
			const File &file = files_.at(path);
			if (text != file.saved->source.text()) {
				overlaid.insert(path);
				if (text != file.unit->source.text()) {
					changes.emplace_back(file.unit, parse_file(path, text));
				}
			}
		}
		for (const std::string &path : overlaid_) {
			if (overlaid.find(path) == overlaid.end()) {
				const File &file = files_.at(path);
				changes.emplace_back(file.unit, file.saved);
			}
		}
		if (!changes.empty() && !compilation_->update(changes)) {
			build(p_buffers);
			return;
		}
		overlaid_ = std::move(overlaid);
	}

public:
	void forget_sources() {
		overlaid_.clear();
		files_.clear();
		compilation_.reset();
	}

	Unit &checked(const std::string &p_path, const Buffers &p_files) {
		sync(p_files);
		Unit &unit = *files_.at(p_path).unit;
		compilation_->check_bodies(unit);
		compilation_->settle_doubt();
		return unit;
	}

	Place definition(const std::string &p_path, const Buffers &p_files, uint32_t p_offset) {
		Unit &unit = checked(p_path, p_files);
		return Queries(*compilation_).definition(unit, p_offset);
	}

	CompletionResult complete(const std::string &p_path, const Buffers &p_files, uint32_t p_offset) {
		Unit &unit = checked(p_path, p_files);
		Queries queries(*compilation_);
		return queries.complete(unit, p_offset);
	}
};

EditorCompletion &editor_completion() {
	static EditorCompletion editor;
	return editor;
}

CodeEdit::CodeCompletionKind option_kind(const Completion &p_item) {
	if (p_item.is_keyword) {
		return CodeEdit::KIND_KEYWORD;
	}
	if (p_item.is_package) {
		return CodeEdit::KIND_PLAIN_TEXT;
	}
	if (p_item.is_const) {
		return CodeEdit::KIND_CONSTANT;
	}
	switch (p_item.kind) {
		case SymbolKind::Class:
		case SymbolKind::Interface:
			return CodeEdit::KIND_CLASS;
		case SymbolKind::Function:
		case SymbolKind::Method:
		case SymbolKind::LocalFunction:
			return CodeEdit::KIND_FUNCTION;
		case SymbolKind::Field:
		case SymbolKind::Property:
			return CodeEdit::KIND_MEMBER;
		default:
			return CodeEdit::KIND_VARIABLE;
	}
}

// CodeEdit merges matching characters to the right of its current word on Enter.
// Its word boundaries differ from AS3 for characters such as '$' and '/'.
CompletionRange editor_word(std::string_view p_source, uint32_t p_caret) {
	CompletionRange word{ p_caret, p_caret, p_caret };
	while (word.begin > 0) {
		const auto c = static_cast<unsigned char>(p_source[word.begin - 1]);
		if (c <= ' ' || (c != '/' && is_symbol(c))) break;
		--word.begin;
	}
	while (word.end < p_source.size()) {
		const auto c = static_cast<unsigned char>(p_source[word.end]);
		if (c <= ' ' || is_symbol(c)) break;
		++word.end;
	}
	return word;
}

std::optional<String> word_edit_text(const Completion &p_item, const CompletionRange *p_word,
		std::string_view p_source) {
	if (!p_word) return std::nullopt;
	const auto &edit = *p_item.edit;
	if (edit.begin > p_word->begin || edit.end != p_word->end) return std::nullopt;
	// CodeEdit can only replace its word. Any earlier part of the compiler's edit must already match.
	const auto preserved = p_source.substr(edit.begin, p_word->begin - edit.begin);
	std::string_view insert = edit.text;
	if (insert.substr(0, preserved.size()) != preserved) return std::nullopt;
	insert.remove_prefix(preserved.size());
	const String text = String::utf8(insert.data(), insert.size());
	if (p_word->caret < p_word->end) {
		const String left = String::utf8(p_source.data() + p_word->begin, p_word->caret - p_word->begin);
		const String right = String::utf8(p_source.data() + p_word->caret, p_word->end - p_word->caret);
		if (text.substr(left.length(), right.length()) != right) return std::nullopt;
	}
	return text;
}

Array editor_options(const CompletionResult &p_result, const CompletionRange *p_word, std::string_view p_source) {
	Array options;
	for (const Completion &item : p_result.items) {
		if (item.additional_edit) continue;
		const String name = String::utf8(item.name.c_str());
		const auto insert = item.edit && !item.is_keyword ? word_edit_text(item, p_word, p_source) : std::optional{ name };
		if (!insert) continue;
		Dictionary option;
		option["kind"] = option_kind(item);
		option["display"] = name;
		option["insert_text"] = *insert;
		option["font_color"] = Color();
		option["icon"] = Variant();
		option["default_value"] = Variant();
		const bool local = !item.is_keyword && !item.is_package &&
				(item.kind == SymbolKind::Local || item.kind == SymbolKind::Parameter);
		option["location"] = local ?
				CodeEdit::LOCATION_LOCAL : CodeEdit::LOCATION_OTHER;
		options.push_back(option);
	}
	return options;
}

} // namespace

void kas3::forget_editor_sources() {
	sources_changed.store(true);
}

void kas3::track_editor_buffer(uint64_t p_script, uint64_t p_editor) {
	editor_tabs().insert_or_assign(p_script, p_editor);
}

void kas3::forget_editor_buffer(uint64_t p_script) {
	editor_tabs().erase(p_script);
}

void kas3::forget_editor_buffers() {
	editor_tabs().clear();
	editor_completion().forget_sources();
}

Dictionary AS3Language::_complete_code(const String &p_code, const String &p_path, Object *) const {
	// CodeEdit sends the whole unsaved document with a caret marker. The compiler uses UTF-8 byte offsets.
	const int64_t caret = p_code.find(String::chr(0xffff));
	if (!Engine::get_singleton()->is_editor_hint() || caret < 0 || !p_path.begins_with("res://")) {
		return {};
	}
	std::string text = utf8(p_code.left(caret));
	strip_byte_order_mark(text);
	const uint32_t offset = static_cast<uint32_t>(text.size());
	text += utf8(p_code.substr(caret + 1));
	const auto buffers = open_buffers(p_path, std::move(text));
	const auto path = utf8(p_path);
	const auto &source = buffers.files.at(path);
	const CompletionRange word = buffers.single_caret ? editor_word(source, offset) : CompletionRange{};
	const Array options = editor_options(editor_completion().complete(path, buffers.files, offset), buffers.single_caret ? &word : nullptr, source);
	Dictionary result;
	result["options"] = options;
	result["force"] = false;
	result["call_hint"] = String();
	result["result"] = OK;
	return result;
}
Dictionary AS3Language::_validate(const String &p_code, const String &p_path, bool, bool p_errors,
		bool p_warnings, bool) const {
	Dictionary result;
	if (!Engine::get_singleton()->is_editor_hint() || !p_path.begins_with("res://") || !kas3::on_main_thread()) return result;
	auto text = utf8(p_code);
	strip_byte_order_mark(text);
	const auto buffers = open_buffers(p_path, std::move(text));
	const Unit &unit = editor_completion().checked(utf8(p_path), buffers.files);
	Diagnostics combined;
	const auto &reported = unit.reported(combined);
	result["valid"] = !reported.has_errors();
	Array errors, warnings;
	for (const auto &issue : reported.items()) {
		if (issue.warning ? !p_warnings : !p_errors) continue;
		const auto pos = unit.source.position(issue.offset);
		Dictionary entry;
		entry["message"] = String::utf8(issue.message.c_str());
		if (issue.warning) {
			entry["start_line"] = pos.line;
			entry["end_line"] = pos.line;
			entry["code"] = 0;
			entry["string_code"] = "AS3";
			warnings.push_back(entry);
		} else {
			const auto line = unit.source.line_text(pos.line);
			entry["line"] = pos.line;
			entry["column"] = pos.column == 1 ? 1 : String::utf8(line.data(), pos.column - 1).length() + 1;
			entry["path"] = p_path;
			errors.push_back(entry);
		}
	}
	result["errors"] = errors;
	result["warnings"] = warnings;
	return result;
}

Dictionary AS3Language::_lookup_code(const String &p_code, const String &, const String &p_path, Object *) const {
	Dictionary result;
	result["result"] = ERR_CANT_RESOLVE;
	result["type"] = LOOKUP_RESULT_SCRIPT_LOCATION;
	const auto caret = p_code.find(String::chr(0xffff));
	if (caret < 0 || !Engine::get_singleton()->is_editor_hint() || !p_path.begins_with("res://") || !kas3::on_main_thread()) return result;
	auto text = utf8(p_code.left(caret));
	strip_byte_order_mark(text);
	const auto offset = static_cast<uint32_t>(text.size());
	text += utf8(p_code.substr(caret + 1));
	const auto buffers = open_buffers(p_path, std::move(text));
	const Place place = editor_completion().definition(utf8(p_path), buffers.files, offset);
	if (!place.unit) return result;
	const String target = String::utf8(place.unit->source.path().c_str());
	if (!target.begins_with("res://")) return result;
	if (target != p_path) {
		const Ref<Resource> script = ResourceLoader::get_singleton()->load(target);
		if (script.is_null()) return result;
		result["script"] = script;
	}
	result["script_path"] = target;
	result["location"] = place.unit->source.position(place.offset).line;
	result["result"] = OK;
	return result;
}
#else
godot::Dictionary AS3Language::_complete_code(const godot::String &, const godot::String &, godot::Object *) const {
	return {};
}
godot::Dictionary AS3Language::_validate(const godot::String &, const godot::String &, bool, bool, bool, bool) const {
	return {};
}
godot::Dictionary AS3Language::_lookup_code(const godot::String &, const godot::String &, const godot::String &, godot::Object *) const {
	return {};
}
#endif
