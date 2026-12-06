extends SceneTree

var failed := false

func _initialize() -> void:
	run.call_deferred()

func check(condition: bool, message: String) -> void:
	if not condition:
		failed = true
		printerr("EDITOR CHECK: ", message)

func has_completion(code: CodeEdit, word: String, kind: int) -> bool:
	for index in code.get_code_completion_options().size():
		var option := code.get_code_completion_option(index)
		if option.display_text == word and option.kind == kind:
			code.set_code_completion_selected_index(index)
			return true
	return false

func ask(code: CodeEdit, line: int, column: int, force := true) -> void:
	code.cancel_code_completion()
	code.set_caret_line(line)
	code.set_caret_column(column)
	code.request_code_completion(force)

func check_concurrency(code: CodeEdit, highlighter: SyntaxHighlighter, keyword: Color) -> void:
	code.text = """package {
	import kumikae.concurrent.Worker;
	public class Player {
		private var worker:Worker.<int,String>;
		private var await:int;
		private async function items():Stream.<int> {
			await Task.delay(0);
			yield 1;
		}
		private async function read():void {
			for each await (var item:int in items()) trace(item);
			worker.po
			Task.ru
		}
	}
}"""
	var settings := EditorInterface.get_editor_settings()
	var flow: Color = settings.get_setting("text_editor/theme/highlighting/control_flow_keyword_color")
	check(highlighter.get_line_syntax_highlighting(5).get(code.get_line(5).find("async"), {}).get("color") == keyword,
		"async function modifier is highlighted")
	for entry in [[6, "await"], [7, "yield"], [10, "await"]]:
		var column := code.get_line(entry[0]).find(entry[1])
		check(highlighter.get_line_syntax_highlighting(entry[0]).get(column, {}).get("color") == flow,
			"%s is highlighted as control flow" % entry[1])
	var legacy := code.get_line(4).find("await")
	check(not highlighter.get_line_syntax_highlighting(4).has(legacy), "await is still a valid AS3 field name")
	ask(code, 11, code.get_line(11).length())
	check(has_completion(code, "post", CodeEdit.KIND_FUNCTION), "typed worker completion offers post")
	ask(code, 12, code.get_line(12).length())
	check(has_completion(code, "run", CodeEdit.KIND_FUNCTION), "Task completion offers run")

func check_concurrent_types(code: CodeEdit) -> void:
	var source := "package {\nimport kumikae.concurrent.Worker;\npublic class Player {\n\tprivate var value:%s;\n}\n}"
	for entry in [["Wor", "Worker", "Worker.<int,int>"], ["Ta", "Task.<T>", "Task.<int>"],
			["St", "Stream", "Stream.<*>"], ["Seq", "Sequence", "Sequence.<*>"]]:
		code.text = source % entry[0]
		ask(code, 3, code.get_line(3).find(";"))
		if has_completion(code, entry[1], CodeEdit.KIND_CLASS):
			code.confirm_code_completion()
			check(code.text == source % entry[2], "inserting %s supplies its type arguments" % entry[1])
		else:
			check(false, "generic type completion offers %s" % entry[1])
	code.text = source.replace("import kumikae.concurrent.Worker;", "") % "Wor"
	ask(code, 3, code.get_line(3).find(";"))
	check(not has_completion(code, "Worker", CodeEdit.KIND_CLASS), "a completion needing a separate import is filtered")

func check_handler_stub(code: CodeEdit) -> void:
	var template := "package { /* 🎮 */\n\tpublic class Player implements Handler {\n\t\t%s\n\t}\n}\n" \
		+ "interface Handler { function onMessage(value:int):String; }"
	var stub := 'public function onMessage(value:int):String {\n\t\t\tthrow new Error("Not implemented");\n\t\t}'
	for declaration in ["public function onM", "onM", "public function onMessage"]:
		code.text = template % declaration
		# The last case leaves an existing matching suffix to the right of the caret.
		ask(code, 2, code.get_line(2).find("onM") + 3)
		if has_completion(code, "onMessage", CodeEdit.KIND_FUNCTION):
			code.confirm_code_completion()
			check(code.text == template % stub, "accepting a typed handler inserts one indented declaration")
		else:
			check(false, "typed interface handler offered for '%s'" % declaration)
	var async_template := template.replace("interface Handler { function", "interface Handler { async function")
	code.text = async_template % "public function onM"
	ask(code, 2, code.get_line(2).length())
	check(not has_completion(code, "onMessage", CodeEdit.KIND_FUNCTION), "inserting async before function needs a second edit")
	code.text = async_template % "public async function onM"
	ask(code, 2, code.get_line(2).length())
	if has_completion(code, "onMessage", CodeEdit.KIND_FUNCTION):
		code.confirm_code_completion(true)
		check(code.text == async_template % stub.replace("public function", "public async function"),
			"replace-completion preserves an existing async modifier")
	else:
		check(false, "async interface method gets a stub with its modifiers in place")
	var dollar_template := template.replace("onMessage", "on$Message")
	code.text = dollar_template % "public function on$M"
	ask(code, 2, code.get_line(2).length())
	if has_completion(code, "on$Message", CodeEdit.KIND_FUNCTION):
		code.confirm_code_completion()
		check(code.text == dollar_template % stub.replace("onMessage", "on$Message"),
			"a dollar sign before Godot's current word stays in the method name")
	else:
		check(false, "an AS3 method name containing a dollar sign gets a stub")
	for declaration in ["function onM", "public function onMwrong"]:
		code.text = template % declaration
		ask(code, 2, code.get_line(2).find("onM") + 3)
		check(not has_completion(code, "onMessage", CodeEdit.KIND_FUNCTION),
			"a declaration needing another edit is not offered for '%s'" % declaration)
	code.text = template % "public function onM"
	code.add_caret(3, 0)
	ask(code, 2, code.get_line(2).length())
	check(not has_completion(code, "onMessage", CodeEdit.KIND_FUNCTION), "handler stubs need one caret")
	code.remove_secondary_carets()

func check_new_script() -> void:
	var viewport := SubViewport.new()
	viewport.gui_embed_subwindows = true
	root.add_child(viewport)
	var dialog := ScriptCreateDialog.new()
	viewport.add_child(dialog)
	dialog.config("Node2D", "res://class.as", false, false)
	dialog.popup_centered()
	for menu in dialog.find_children("*", "OptionButton", true, false):
		for index in menu.item_count:
			if menu.get_item_text(index) == "ActionScript":
				menu.select(index)
				menu.item_selected.emit(index)
	await process_frame
	check(dialog.get_ok_button().disabled, "a reserved word cannot name an AS3 script")
	if not dialog.get_ok_button().disabled:
		viewport.queue_free()
		return
	dialog.config("Node2D", "res://SceneWidget.as", false, false)
	await process_frame
	var created: Array[Script] = []
	dialog.script_created.connect(func(script: Script): created.append(script))
	dialog.get_ok_button().pressed.emit()
	check(created.size() == 1 and FileAccess.file_exists(created[0].resource_path), "create AS3 script from the editor")
	if not created.is_empty():
		check(created[0].get_instance_base_type() == &"Node2D", "new script immediately has its chosen base")
		var node := Node2D.new()
		node.set_script(created[0])
		var host: Node = EditorInterface.get_base_control()
		while host and not host.has_signal("script_add_function_request"):
			host = host.get_parent()
		check(host != null, "editor exposes the signal connection request")
		if host:
			for attempt in 2:
				host.emit_signal("script_add_function_request", node, "_on_changed", PackedStringArray(["value:int"]))
			var stored := FileAccess.get_file_as_string(created[0].resource_path)
			check(stored.count("public function _on_changed(") == 1, "connecting a signal creates one class method")
			check(stored.find("public function _on_changed(") < stored.find("}"), "handler is inside the target class")
		node.free()
	dialog.config("JSON", "res://SceneData.as", false, false)
	dialog.get_ok_button().pressed.emit()
	check(created.size() == 2 and "extends godot.GodotJSON" in created[1].source_code,
		"template uses the AS3 spelling of the engine base")
	viewport.queue_free()

func run() -> void:
	var scripts := EditorInterface.get_script_editor()
	await process_frame
	while EditorInterface.get_resource_filesystem().is_scanning():
		await process_frame
	scripts.goto_help("class_name:Node")
	await check_new_script()
	var helper := load("res://Plain.as") as Script
	EditorInterface.edit_script(helper)
	check(scripts.get_current_script() == helper, "a plain ActionScript helper opens in the Script editor")
	var script := load("res://Player.as") as Script
	EditorInterface.edit_script(script)
	var editor := scripts.get_current_editor()
	if editor == null or not editor.get_base_editor() is CodeEdit:
		printerr("EDITOR CHECK: Player.as did not open in the Script editor")
		quit(1)
		return
	var code := editor.get_base_editor() as CodeEdit
	var saved := code.text
	code.text = "package {\npublic class Player extends godot.Node {\npublic var score:MissingType;\n}\n}"
	var validation := code.get_parent()
	while not validation.has_signal("validate_script"):
		validation = validation.get_parent()
	validation.emit_signal("validate_script")
	check(code.get_line_background_color(2).a > 0, "unknown types mark the unsaved line")
	code.set_line(2, "public var score:int;")
	validation.emit_signal("validate_script")
	check(code.get_line_background_color(2).a == 0, "repair clears the error")
	code.set_line(2, "public var helper:Plain;")
	code.emit_signal("symbol_lookup", "Plain", 2, 20)
	check(scripts.get_current_script() == helper, "go to definition opens the AS3 class")
	EditorInterface.edit_script(script)
	code.text = saved
	var location := code.text.split("\n").find("\t\t\tmoveAndSlide();")
	check(location >= 0, "motion statement is in the AS3 buffer")
	if location >= 0:
		var source_location := "res://Player.as:%d" % (location + 1)
		code.set_line_as_breakpoint(location, true)
		check(scripts.get_breakpoints().has(source_location), "AS3 gutter registers a one-based Godot source breakpoint")
		code.set_line_as_breakpoint(location, false)
		check(not scripts.get_breakpoints().has(source_location), "AS3 gutter clears the source breakpoint")
	var highlighter := code.syntax_highlighter
	var settings := EditorInterface.get_editor_settings()
	var keyword: Color = settings.get_setting("text_editor/theme/highlighting/keyword_color")
	check(highlighter.get_line_syntax_highlighting(0).get(0, {}).get("color") == keyword,
		"package is highlighted automatically")

	code.text = "package {\n  import godot.*;\n  public class Player extends CharacterBody2D {\n" \
		+ "    /* comment\n       still a comment */\n" \
		+ '    public function tryIt():void { var caption:String = "é"; var localSpeed:Number = 100; localSp\n' \
		+ "      this.moveAndSl\n      var other:Plain;\n      other.hel\n    }\n  }\n}"
	var comment: Color = settings.get_setting("text_editor/theme/highlighting/comment_color")
	check(highlighter.get_line_syntax_highlighting(4).get(0, {}).get("color") == comment,
		"a multiline comment stays colored on the next line")
	var string_color: Color = settings.get_setting("text_editor/theme/highlighting/string_color")
	check(highlighter.get_line_syntax_highlighting(5).get(code.get_line(5).find('"'), {}).get("color") == string_color,
		"a quoted string has the editor's string color")
	check(highlighter.get_line_syntax_highlighting(5).get(code.get_line(5).find("var localSpeed"), {}).get("color") == keyword,
		"highlighting columns after Unicode use Godot's character offsets")
	ask(code, 5, code.get_line(5).length(), false)
	check(has_completion(code, "localSpeed", CodeEdit.KIND_VARIABLE), "completion sees an unsaved local after Unicode")
	code.confirm_code_completion()
	check(code.get_line(5).ends_with("localSpeed"), "Godot inserts the selected completion")
	ask(code, 6, code.get_line(6).length())
	check(has_completion(code, "moveAndSlide", CodeEdit.KIND_FUNCTION), "completion sees an inherited Godot method")
	ask(code, 8, code.get_line(8).length())
	check(has_completion(code, "hello", CodeEdit.KIND_FUNCTION), "completion reads another ActionScript file")
	ask(code, 4, 12)
	check(code.get_code_completion_options().is_empty(), "comments do not show completions")

	EditorInterface.edit_script(helper)
	var helper_code := scripts.get_current_editor().get_base_editor() as CodeEdit
	helper_code.text = helper_code.text.replace("hello()", "helloFromTab()")
	EditorInterface.edit_script(script)
	ask(code, 8, code.get_line(8).length())
	check(has_completion(code, "helloFromTab", CodeEdit.KIND_FUNCTION),
		"completion reads another tab's unsaved code without a request in that tab")
	check(not has_completion(code, "hello", CodeEdit.KIND_FUNCTION), "the unsaved tab replaces the saved declaration")
	check(scripts.close_file(helper.resource_path) == OK, "the helper tab closes and discards its edit")
	ask(code, 8, code.get_line(8).length())
	check(has_completion(code, "hello", CodeEdit.KIND_FUNCTION), "discarding a tab restores the saved declaration")
	check(not has_completion(code, "helloFromTab", CodeEdit.KIND_FUNCTION), "discarded declarations stop completing")

	helper.source_code = FileAccess.get_file_as_string("res://Plain.as").replace("hello()", "helloSaved()")
	var save_path := ProjectSettings.globalize_path("res://Plain.as")
	var writer := Thread.new()
	# An absolute path exercises the saver without Godot's editor-only res:// save callback on the worker.
	var started := writer.start(func() -> Error: return ResourceSaver.save(helper, save_path))
	check(started == OK, "the helper save starts on a worker")
	if started == OK:
		ask(code, 8, code.get_line(8).length())
		check(writer.wait_to_finish() == OK, "the helper saves on the worker")
		ask(code, 8, code.get_line(8).length())
		check(has_completion(code, "helloSaved", CodeEdit.KIND_FUNCTION), "completion sees the worker's saved declaration")

	code.set_line(5, '    public function tryIt():void { var pattern:RegExp = /"/; var ratio:Number = 4 / 2;')
	var pattern := code.get_line(5).find("/")
	var division := code.get_line(5).rfind("/")
	var syntax := highlighter.get_line_syntax_highlighting(5)
	var symbol: Color = settings.get_setting("text_editor/theme/highlighting/symbol_color")
	check(syntax.get(pattern, {}).get("color") == string_color, "an AS3 regular expression is colored as a literal")
	check(syntax.get(division, {}).get("color") == symbol, "a division operator is colored as a symbol")

	check_concurrency(code, highlighter, keyword)
	check_handler_stub(code)
	check_concurrent_types(code)
	code.text = script.source_code + "// saved from the Script editor\n"
	scripts.save_all_scripts()
	check(FileAccess.get_file_as_string(script.resource_path).ends_with("// saved from the Script editor\n"),
		"Godot can save edits to an ActionScript file")
	print("EDITOR ", "failed" if failed else "passed")
	quit(1 if failed else 0)
