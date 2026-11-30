extends Node

@onready var probe = $Probe
var frames := 0
var elapsed := 0

func _ready() -> void:
	probe.start()

func _process(_delta: float) -> void:
	elapsed += 1
	if elapsed == 600:
		print("PARALLEL_WEB timeout frames=%s capacity=%s" % [frames, probe.capacity])
		get_tree().quit(1)
	if probe.running:
		frames += 1
	if probe.finished:
		print("PARALLEL_WEB ok=%s frames=%s capacity=%s" % [probe.valid, frames, probe.capacity])
		get_tree().quit(0 if probe.valid else 1)
