extends Node

@onready var probe = $Probe

func _ready() -> void:
	var file := "res://WorkerReload.as"
	var original := FileAccess.get_file_as_string(file)
	probe.open()
	var ids := [probe.send(2), probe.send(-1)]
	var edited := original.replace("v1/", "v2/").replace("n * 1", "n * 3")
	if OS.has_feature("web"):
		if !JavaScriptBridge.get_interface("workerReload").replaceSource(file, edited):
			return
	else:
		var writer := FileAccess.open(file, FileAccess.WRITE)
		writer.store_string(edited)
		writer.close()
		for index in Engine.get_script_language_count():
			var language := Engine.get_script_language(index)
			if language is AS3Language:
				language.reload_scripts()
	ids.append(probe.send(3))
	probe.close()
	var expires := Time.get_ticks_msec() + 5000
	while not probe.log.ends_with("3/21 ") and Time.get_ticks_msec() < expires:
		await get_tree().process_frame
	print("WORKER_RELOAD ids=", ids, " replies=", probe.log)
	get_tree().quit(0 if ids == [1, 2, 3] and probe.log == "v2/1/12 error/2 v2/3/21 " else 1)
