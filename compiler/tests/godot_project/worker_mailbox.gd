extends Node

@onready var probe = $Probe
var frame := 0
var quiet_frames := 0
var delivered_later := false

func _ready() -> void:
	probe.startWork()
	delivered_later = probe.failures == 0 and probe.replies == 0

func _process(_delta: float) -> void:
	frame += 1
	if probe.failures == 1 and probe.replies == 1 and probe.jobResult == 42:
		quiet_frames += 1
	if quiet_frames < 3 and frame < 600:
		return
	set_process(false)  # A mobile app can keep running after SceneTree.quit().
	var trace: String = probe.errorTrace if probe.errorTrace != null else ""
	var located := trace.contains("MailboxHandler/failRequest()") and trace.contains("MailboxHandler/onMessage()") and trace.contains("WorkerDelivery.as:")
	var web := OS.has_feature("web")
	var shared := not web or bool(JavaScriptBridge.eval("globalThis.crossOriginIsolated === true"))
	var capabilities := bool(probe.hasImage == (not web) and probe.hasSharedCells == shared and probe.transferChecked)
	var ok := bool(capabilities and probe.signalChecked and delivered_later and probe.firstID == 1 and probe.failedID == 1 and probe.secondID == 2 and probe.replyID == 2 and probe.failures == 1 and probe.replies == 1 and probe.copied and probe.closed and located and probe.jobError and probe.jobResult == 42)
	print("WORKER_MAILBOX ok=%s failed_id=%d reply_id=%d failures=%d replies=%d copy=%s closed=%s source=%s job=%d image=%s shared=%s transfer=%s signal=%s" %
			[ok, probe.failedID, probe.replyID, probe.failures, probe.replies, probe.copied, probe.closed, located, probe.jobResult, probe.hasImage, probe.hasSharedCells, probe.transferChecked, probe.signalChecked])
	if not ok:
		print(trace)
	get_tree().quit(0 if ok else 1)
