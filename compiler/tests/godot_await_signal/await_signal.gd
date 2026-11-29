extends Node

class Emitter extends Object:
	signal one(value: int)
	signal gate
	signal empty
	signal pair(number: int, text: String)

@onready var probe = $Probe
var emitter := Emitter.new()
var frames := 0
var inline_ok := false
var initially_deferred := false
var saved_connections: Array

func _ready() -> void:
	if "--unobserved" in OS.get_cmdline_user_args():
		emitter.free()
		set_process(false)
		probe.debugFailure()
		return
	probe.watch("inline", emitter.one)
	probe.watchTimer()
	var waiting := int(Performance.get_custom_monitor("Kumikae/Waiting Tasks"))
	var timers := int(Performance.get_custom_monitor("Kumikae/Timers"))
	var jobs := int(Performance.get_custom_monitor("Kumikae/Running Jobs"))
	for index in Engine.get_script_language_count():
		var language := Engine.get_script_language(index)
		if language is AS3Language:
			language.dump_waiting_tasks()
	print("ASYNC_MONITORS waiting=%d timers=%d jobs=%d" % [waiting, timers, jobs])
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
	probe.watchStreams(emitter.one, emitter.gate, vanishing.empty)
	emitter.one.emit(1)
	emitter.one.emit(2)
	emitter.one.emit(3)
	emitter.gate.emit()
	saved_connections = vanishing.empty.get_connections()
	vanishing.free()
	probe.watch("deferred", emitter.one)
	var thread := Thread.new()
	thread.start(func(): emitter.one.emit(6))
	thread.wait_to_finish()
	initially_deferred = probe.deferredValue == 0

func _process(_delta: float) -> void:
	frames += 1
	if (probe.deferredValue != 6 or not probe.lostEmitter or not probe.streamEnded) and frames < 120:
		return
	var deferred_ok := bool(initially_deferred and probe.deferredValue == 6)
	var typed_ok := bool(probe.childName == "signal_child")
	var stale_ok := true
	probe.watch("inline", emitter.one)
	var old_callable: Callable = emitter.one.get_connections()[0]["callable"]
	emitter.one.emit(20)
	probe.watch("inline", emitter.one)
	if old_callable.is_valid():
		old_callable.call(50)
	stale_ok = probe.inlineValue == 20
	emitter.one.emit(21)
	stale_ok = stale_ok and probe.inlineValue == 21
	var streams_ok := bool(probe.queued == 123 and probe.latest == 13 and probe.streamEnded and emitter.one.get_connections().is_empty())
	var ok := bool(stale_ok and streams_ok and inline_ok and deferred_ok and probe.normalized and probe.noArguments and probe.lostEmitter and typed_ok)
	print("AWAIT_SIGNAL ok=%s inline=%s deferred=%s empty=%s array=%s cancelled=%s typed=%s streams=%s" %
			[ok, inline_ok, deferred_ok, probe.noArguments, probe.normalized, probe.lostEmitter, typed_ok, streams_ok])
	emitter.free()
	get_tree().quit(0 if ok else 1)
