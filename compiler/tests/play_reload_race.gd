# Hold the second compiler while applying the third edit. The stale library is
# published while the newest compiler is still waiting for this game.
extends SceneTree

const CACHE := "res://.godot/kas3/"
var script_node := Node.new()
var language: ScriptLanguage
var stage := 0
var since := 0
var started := Time.get_ticks_msec()

func _initialize() -> void:
	for i in Engine.get_script_language_count():
		var candidate := Engine.get_script_language(i)
		if candidate.has_method("watch_looks"):
			language = candidate
	script_node.set_script(load("res://Version.as"))
	root.add_child(script_node)

func edit(version: int) -> void:
	var file := FileAccess.open("res://Version.as", FileAccess.WRITE)
	file.store_string("package { import godot.*; public class Version extends Node { public function version():int { return %d; } } }" % version)
	file.close()
	language.call("reload_scripts")

func release(build: int) -> void:
	FileAccess.open(CACHE + "release-%d" % build, FileAccess.WRITE).close()

func libraries() -> int:
	var count := 0
	for name in DirAccess.get_files_at(CACHE):
		if name.begins_with("libkas3_program_") and not name.contains(".tmp."):
			count += 1
	return count

func _process(_delta: float) -> bool:
	if Time.get_ticks_msec() - started > 90000:
		push_error("Native edit race timed out in stage %d" % stage)
		quit(1)
		return false
	if stage >= 2 and script_node.call("version") != 3:
		push_error("A superseded native edit replaced the latest script")
		quit(1)
		return false
	if stage == 0 and libraries() == 1:
		edit(2)
		if script_node.call("version") != 2:
			quit(1)
		stage = 1
	elif stage == 1 and FileAccess.file_exists(CACHE + "started-2"):
		edit(3)
		release(2)
		stage = 2
	elif stage == 2 and FileAccess.file_exists(CACHE + "started-3"):
		since = language.call("watch_looks")
		stage = 3
	elif stage == 3 and language.call("watch_looks") >= since + 4:
		print("RACE releasing latest build")
		release(3)
		stage = 4
	elif stage == 4 and libraries() == 3:
		since = language.call("watch_looks")
		stage = 5
	elif stage == 5 and language.call("watch_looks") >= since + 5:
		print("RACE final version ", script_node.call("version"))
		quit()
	return false
