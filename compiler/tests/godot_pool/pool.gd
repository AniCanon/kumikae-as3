extends Node

@onready var probe = $Probe
var release := Semaphore.new()
var entered := Semaphore.new()
var blocker := -1
var frames := 0
var queued := false
var configured: int = ProjectSettings.get_setting("threading/worker_pool/max_threads")

func _ready() -> void:
	if configured > 0:
		blocker = WorkerThreadPool.add_task(func():
			entered.post()
			release.wait()
		)
		entered.wait()
	probe.start()
	queued = probe.started() == 0 and probe.result == 0

func _process(_delta: float) -> void:
	frames += 1
	if frames == 3 and blocker >= 0:
		queued = probe.started() == 0 and probe.result == 0
		release.post()
		WorkerThreadPool.wait_for_task_completion(blocker)
	if frames <= 3 or (probe.result == 0 and frames < 120):
		return
	var parallel: int = probe.parallel()
	var expected := 142 if "--native-job" in OS.get_cmdline_user_args() else 42
	var ok: bool = probe.workers == configured and queued and probe.result == expected and parallel == 14
	print("GODOT_POOL workers=%s queued=%s result=%s parallel=%s" % [probe.workers, queued, probe.result, parallel])
	get_tree().quit(0 if ok else 1)
