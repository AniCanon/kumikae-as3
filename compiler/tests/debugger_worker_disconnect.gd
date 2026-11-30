# Close a real Godot remote debugger connection while it is inspecting a stopped worker.
extends SceneTree

var server := TCPServer.new()
var peer := PacketPeerStream.new()
var client: StreamPeerTCP
var started := Time.get_ticks_msec()

func _initialize() -> void:
	if server.listen(0, "127.0.0.1") != OK:
		quit(1)
		return
	var ready := FileAccess.open("res://port", FileAccess.WRITE)
	ready.store_line(str(server.get_local_port()))
	ready.close()

func _process(_delta: float) -> bool:
	if Time.get_ticks_msec() - started > 12000:
		printerr("No worker stack before disconnection")
		quit(1)
	if not client and server.is_connection_available():
		client = server.take_connection()
		peer.stream_peer = client
	if client:
		client.poll()
		while peer.get_available_packet_count():
			var event: Variant = peer.get_var(false)
			if event is Array and event.size() == 3:
				if event[0] == "debug_enter":
					if event[2].size() < 2 or event[2][1] != "Breakpoint":
						printerr("Worker pause must be reported as a user breakpoint ", event)
						quit(1)
						return false
					peer.put_var(["get_stack_dump", event[1], []])
				if event[0] == "stack_dump":
					if event[2].size() < 4 or event[2][3] != "Calculator/onMessage":
						printerr("Unexpected worker frame ", event)
						quit(1)
					else:
						print("DISCONNECT AT ", event[2])
						peer.stream_peer = null
						client.disconnect_from_host()
						quit(0)
					return false
	return false
