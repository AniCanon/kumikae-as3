extends Node

@onready var probe = $Probe
var idle := 0
var job := -1
var started := 0
var received := 0
var last := 0
var worst := 0
enum Phase { COLD, IDLE, WAITING, CHECK }
var phase := Phase.COLD
var first_frames := 0
var cold := []
var rows := []
var is_worker := false

func _ready():
	started = Time.get_ticks_usec()
	last = started
	probe.start()
	probe.submit(0, true, 1)


func _process(_delta):
	var now := Time.get_ticks_usec()
	if phase == Phase.COLD:
		first_frames += 1
		worst = maxi(worst, now - last)
		last = now
		if probe.resultReady:
			if probe.errorMessage:
				print("TERRAIN_RESULT error " + probe.errorMessage)
				set_process(false)
				return
			cold = [now - started, worst, first_frames, probe.checksum()]
			phase = Phase.IDLE
		return
	if phase == Phase.IDLE:
		idle += 1
		if idle < 3: return
		job += 1
		if job == 32:
			probe.finish()
			print("TERRAIN_RESULT " + JSON.stringify({"cold": cold, "pairs": rows}))
			set_process(false)
			return
		is_worker = (job % 2 == 1) != (int(job / 2) % 2 == 1)
		last = now
		started = now
		worst = 0
		probe.submit(0x12345678 + (int(job / 2) % 2), is_worker)
		if probe.resultReady:
			received = Time.get_ticks_usec() - started
			phase = Phase.CHECK
		else: phase = Phase.WAITING
		return
	worst = maxi(worst, now - last)
	last = now
	if phase == Phase.WAITING:
		if not probe.resultReady: return
		received = now - started
		phase = Phase.CHECK
		return
	if probe.errorMessage:
		print("TERRAIN_RESULT error " + probe.errorMessage)
		set_process(false)
		return
	rows.append([job, is_worker, received, worst, probe.checksum()])
	phase = Phase.IDLE
	idle = 0
