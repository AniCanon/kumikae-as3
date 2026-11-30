extends Node

@onready var probe = $Probe

func write_edit(source: String) -> void:
	var writer := FileAccess.open("res://JobReload.as", FileAccess.WRITE)
	writer.store_string(source)
	writer.close()
	for index in Engine.get_script_language_count():
		var language := Engine.get_script_language(index)
		if language is AS3Language:
			language.reload_scripts()

func entered() -> bool:
	probe.startJob()
	var expires := Time.get_ticks_msec() + 5000
	while not probe.entered() and Time.get_ticks_msec() < expires:
		await get_tree().process_frame
	return probe.entered()

func result() -> int:
	var expires := Time.get_ticks_msec() + 5000
	while probe.result == 0 and Time.get_ticks_msec() < expires:
		await get_tree().process_frame
	return probe.result

func _ready() -> void:
	var source := FileAccess.get_file_as_string("res://JobReload.as")
	if not await entered():
		get_tree().quit(1)
		return
	var edited := source.replace("return 1;", "return 2;")
	write_edit(edited.replace("new OnlyInJobStatic()", "null").replace("class OnlyInJobStatic {}", ""))
	probe.releaseJob()
	var preserved := await result()
	if preserved != 17 or probe.version() != 1 or not await entered():
		print("JOB_RELOAD after rejection=", preserved, " version=", probe.version())
		get_tree().quit(1)
		return
	write_edit(edited)
	var cancelled := await result()
	print("JOB_RELOAD after rejection=", preserved, " after acceptance=", cancelled, " version=", probe.version())
	get_tree().quit(0 if cancelled == -1 and probe.version() == 2 else 1)
