extends Node

var frames := 0
@onready var probe = $Probe

func _ready() -> void:
	probe.start()

func _process(_delta: float) -> void:
	frames += 1
	if not probe.status and frames < 240:
		return
	print("WORKER_IMAGE ", probe.status)
	get_tree().quit(0 if probe.status == "ok" else 1)
