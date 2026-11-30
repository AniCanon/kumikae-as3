# Test peer for the stock Godot remote debugger. Listens only on the host loopback interface.
extends SceneTree

var server := TCPServer.new()
var peer := PacketPeerStream.new()
var stream: StreamPeerTCP
var target: int
var stops := 0
var remaining := 0
var locals := {}
var expected: PackedStringArray
var started := Time.get_ticks_msec()

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	expected = args[1].split(",")
	if server.listen(args[0].to_int(), "127.0.0.1") != OK:
		quit(1)
		return
	print("LISTENING ", server.get_local_port())

func _process(_delta: float) -> bool:
	if Time.get_ticks_msec() - started > 90000:
		printerr("Timed out after ", stops, " AS3 stops")
		quit(1)
	if not stream and server.is_connection_available():
		stream = server.take_connection()
		peer.stream_peer = stream
		print("CONNECTED")
	if stream:
		stream.poll()
		while peer.get_available_packet_count():
			var message: Variant = peer.get_var(false)
			if message is Array and message.size() == 3:
				handle(message[0], message[1], message[2])
	return false

func handle(command: String, thread: int, data: Array) -> void:
	match command:
		"debug_enter":
			target = thread
			stops += 1
			peer.put_var(["get_stack_dump", target, []])
		"stack_dump":
			print("STOP ", stops, " ", data)
			if (stops > expected.size() or data.size() < 4 or data[1] != "res://DebugProbe.as"
					or data[2] != expected[stops - 1].to_int() or data[3] != "DebugProbe/work"):
				printerr("Unexpected AS3 source location")
				quit(1)
				return
			peer.put_var(["get_stack_frame_vars", target, [0]])
		"stack_frame_vars":
			remaining = data[0]
			locals.clear()
		"stack_frame_var":
			locals[data[0]] = data[3]
			remaining -= 1
			if remaining == 0:
				print("LOCALS ", locals)
				if locals.get("id") != 1 or locals.get("saved") != 10 or locals.get("unused") != 101:
					printerr("Selected AS3 activation lost its locals")
					quit(1)
					return
				if stops == 1:
					var waits: Array = locals.get("Suspended tasks", [])
					if waits.size() != 1 or waits[0].locals.get("id") != 2 or waits[0].locals.get("unused") != 102:
						printerr("Missing sibling's suspended locals")
						quit(1)
						return
				peer.put_var(["continue" if stops == expected.size() else "next", target, []])
		"output":
			if stops == expected.size() and str(data).contains("finished 1 10"):
				print("MOBILE AS3 DEBUGGER PASSED")
				quit(0)
