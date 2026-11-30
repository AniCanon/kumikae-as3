extends Node

signal ready_for_result(value: int)
@onready var game = $Game

func apply_edit(path: String, source: String) -> void:
	FileAccess.open(path, FileAccess.WRITE).store_string(source)
	for i in Engine.get_script_language_count():
		var language := Engine.get_script_language(i)
		if language is AS3Language:
			language.reload_scripts()

func library_count() -> int:
	var count := 0
	for file in DirAccess.get_files_at("res://.godot/kas3"):
		if file.begins_with("libkas3_program_") and !file.contains(".tmp."):
			count += 1
	return count

func _ready() -> void:
	if OS.get_environment("KAS3_WARM_NATIVE") == "1":
		print("WARM ", game.edits())
		get_tree().quit()
		return
	game.bootstrap()
	var first = game.post(2)
	var path := "res://NativeEdit.as"
	var edited := FileAccess.get_file_as_string(path).replace("shared + 1", "shared + 3").replace("n * 1", "n * 3")
	apply_edit(path, edited)
	if OS.get_environment("KAS3_MANUAL_NATIVE") == "1":
		await get_tree().create_timer(1.0).timeout
		print("MANUAL_EDIT ", game.edits())
		get_tree().quit()
		return
	var second = game.post(3)
	game.prepare(ready_for_result)
	# This edit compiles, but removes the construction site of a still-open mailbox.
	apply_edit(path, edited.replace("new Worker.<int,int>(Accumulator, reply, failed)", "null"))
	apply_edit(path, edited.replace("LiveOnlyInStatic", "DifferentStaticValue"))
	var expires := Time.get_ticks_msec() + OS.get_environment("KAS3_TEST_BUILD_SECONDS").to_int() * 1000
	while library_count() < 2 and Time.get_ticks_msec() < expires:
		await get_tree().process_frame
	# Give the poller two intervals with the build ready and a job still in flight.
	await get_tree().create_timer(0.60).timeout
	print("NATIVE_EDIT deferred=", !FileAccess.file_exists("res://native_is_ready"))
	game.releaseJob()
	while !FileAccess.file_exists("res://native_is_ready") and Time.get_ticks_msec() < expires:
		await get_tree().process_frame
	if !FileAccess.file_exists("res://native_is_ready"):
		print("NATIVE_EDIT timed out waiting for compiled edits")
		get_tree().quit(1)
		return
	var third = game.post(5)
	ready_for_result.emit(7)
	while (!game.replies.ends_with("3/36 ") or game.waited != 7) and Time.get_ticks_msec() < expires:
		await get_tree().process_frame
	print("NATIVE_EDIT ", [first, second, third], " ", game.replies, " result=", game.result())
	apply_edit(path, edited.replace("private var sum:int", "private var sum:MissingEditType"))
	print("NATIVE_EDIT rejected value=", game.boxValue(), " job=", game.jobValue)
	game.prepare(ready_for_result)
	apply_edit(path, edited.replace("n + 20", "n + 30"))
	while game.cancelledJobs == 0 and Time.get_ticks_msec() < expires:
		await get_tree().process_frame
	print("NATIVE_EDIT accepted cancellations=", game.cancelledJobs)
	print("NATIVE_EDIT next constructor=", game.boxValue(), " closures=", game.result())
	get_tree().quit()
