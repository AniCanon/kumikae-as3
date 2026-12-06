#include "language.h"
#include "script.h"

#ifndef KAS3_RUNTIME_ONLY
#include "lexer.h"
#include "godot_calls.h"
#endif

using namespace godot;

String AS3Language::_validate_path(const String &p_path) const {
#ifndef KAS3_RUNTIME_ONLY
	const auto name = p_path.get_file().get_basename().utf8();
	kas3::Source source("", name.get_data());
	kas3::Diagnostics diagnostics;
	kas3::Lexer lexer(source, diagnostics);
	const kas3::Token token = lexer.next();
	if (token.kind != kas3::TokenKind::Identifier || token.length != source.text().size()) {
		return "Use an ActionScript class name for the filename.";
	}
#else
	(void)p_path;
#endif
	return "";
}

Ref<Script> AS3Language::_make_template(const String &, const String &p_name, const String &p_base) const {
	Ref<AS3Script> script;
	script.instantiate();
	String base = p_base;
#ifndef KAS3_RUNTIME_ONLY
	base = String::utf8(kas3::as3_engine_name(p_base.utf8().get_data()).c_str());
#endif
	script->_set_source_code("package {\n\tpublic class " + p_name + " extends godot." + base + " {\n\t}\n}\n");
	return script;
}
