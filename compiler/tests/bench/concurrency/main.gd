extends Node

func _ready() -> void:
	measure.call_deferred()

func resident_kib() -> int:
	var output: Array = []
	var status := OS.execute("/bin/ps", PackedStringArray(["-o", "rss=", "-p", str(OS.get_process_id())]), output)
	if status != 0 or output.is_empty():
		push_error("Could not sample process resident memory")
		return -1
	return int(str(output[0]).strip_edges())

func measure() -> void:
	var args := OS.get_cmdline_user_args()
	var test := args[0]
	var lang := args[1]
	var samples := int(args[2])
	var warmup := int(args[3])
	var quiet := test in ["PendingAwaits", "EmptyFrame"]
	var bench := Node.new()
	var script := ("AsCase" if lang == "as" else "CsCase") if test == "EmptyFrame" else test
	bench.set_script(load("res://cases/%s.%s" % [script, lang]))
	add_child(bench)
	var pulse := &"pulse" if bench.has_signal(&"pulse") else &"Pulse"
	var existing := bench.get_signal_connection_list(pulse).size() if test == "PendingAwaits" else 0
	var before := resident_kib() if quiet else 0
	bench.call("setup")
	if quiet:
		print("RSS_DELTA %d" % (resident_kib() - before))
	for i in range(-warmup, samples):
		await get_tree().process_frame
		bench.call("prepare")
		var start := Time.get_ticks_usec()
		if quiet:
			await get_tree().process_frame
		else:
			bench.call("begin")
			while not bench.call("finished"):
				await get_tree().process_frame
		var elapsed := Time.get_ticks_usec() - start
		var error: String = bench.call("problem")
		if error != "":
			printerr(test + ": " + error)
			get_tree().quit(1)
			return
		if i >= 0:
			print("SAMPLE %d %.0f" % [elapsed, float(bench.call("checksum"))])
	if test == "PendingAwaits":
		var connected := bench.get_signal_connection_list(pulse).size() - existing
		if connected != 50000:
			printerr("Expected 50000 waiting listeners, found %d" % connected)
			get_tree().quit(1)
			return
	print("FINISHED")
	get_tree().quit()
