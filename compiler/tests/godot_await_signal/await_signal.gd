extends Node

class Emitter extends Object:
	signal one(value: int)
	signal empty
	signal pair(number: int, text: String)

@onready var probe = $Probe
var emitter := Emitter.new()
var frames := 0
var inline_ok := false
var initially_deferred := false

func _ready() -> void:
	probe.watch("inline", emitter.one)
	emitter.one.emit(7)
	inline_ok = probe.inlineValue == 7
	probe.watch("empty", emitter.empty)
	emitter.empty.emit()
	probe.watch("many", emitter.pair)
	emitter.pair.emit(9, "ok")
	probe.watchChild()
	var child := Node.new()
	child.name = "signal_child"
	probe.add_child(child)
	var vanishing := Emitter.new()
	probe.watch("cancel", vanishing.empty)
	vanishing.free()
	probe.watch("deferred", emitter.one)
	var thread := Thread.new()
	thread.start(func(): emitter.one.emit(6))
	thread.wait_to_finish()
	initially_deferred = probe.deferredValue == 0

func _process(_delta: float) -> void:
	frames += 1
	if (probe.deferredValue != 6 or not probe.lostEmitter) and frames < 120:
		return
	var deferred_ok := bool(initially_deferred and probe.deferredValue == 6)
	var typed_ok := bool(probe.childName == "signal_child")
	var ok := bool(inline_ok and deferred_ok and probe.normalized and probe.noArguments and probe.lostEmitter and typed_ok)
	print("AWAIT_SIGNAL ok=%s inline=%s deferred=%s empty=%s array=%s cancelled=%s typed=%s" %
			[ok, inline_ok, deferred_ok, probe.noArguments, probe.normalized, probe.lostEmitter, typed_ok])
	emitter.free()
	get_tree().quit(0 if ok else 1)
