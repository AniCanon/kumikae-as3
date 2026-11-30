@tool
extends EditorPlugin

var step := 0
var code: CodeEdit
var call_line: int

func _enter_tree() -> void:
	call_deferred("seed")

func seed() -> void:
	var source: Script = load("res://DebugMail.as")
	EditorInterface.edit_script(source)
	code = EditorInterface.get_script_editor().get_current_editor().get_base_editor()
	for index in code.get_line_count():
		if code.get_line(index).strip_edges() == "saved = bump(saved);":
			call_line = index + 1
			code.set_line_as_breakpoint(index, true)
			FileAccess.open("res://editor-ready", FileAccess.WRITE).close()
			return

func _process(_delta: float) -> void:
	if step > 1:
		return
	var panel := EditorInterface.get_base_control().find_child("Web Workers", true, false)
	if panel == null:
		return
	var stack := panel.find_child("Stack", true, false) as ItemList
	var values := panel.find_child("Variables", true, false) as ItemList
	if not stack or not values or stack.item_count == 0:
		return
	var rows := {}
	for i in values.item_count:
		var pair := values.get_item_text(i).split(" = ", true, 1)
		if pair.size() == 2:
			rows[pair[0]] = pair[1]
	var frame := stack.get_item_text(0)
	if not "onMessage" in frame or not frame.ends_with("DebugMail.as:" + str(call_line + step)):
		return
	if float(rows.get("saved", -1)) != 21 + step or float(rows.get("this.calls", -1)) != step:
		return
	for button in panel.find_children("*", "Button", true, false):
		if button.text == ("Step Over" if step == 0 else "Continue") and not button.disabled:
			var worker := panel.find_child("Workers", true, false) as OptionButton
			var record := FileAccess.open("res://web-stop" + str(step), FileAccess.WRITE)
			record.store_line(str(worker.get_item_text(worker.selected), " ", frame, " ", rows))
			record.close()
			if step == 1:
				code.set_line_as_breakpoint(call_line - 1, false)
			step += 1
			button.pressed.emit()
			return
