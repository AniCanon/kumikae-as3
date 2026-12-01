# Translates Godot's binary Variant debugger protocol using the same engine as the game.
extends SceneTree

var control := StreamPeerTCP.new()
var listener := TCPServer.new()
var game: StreamPeerTCP
var packets := PacketPeerStream.new()
var input := PackedByteArray()
var ready := false

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	# Godot's RemoteDebuggerPeerTCP accepts frames up to 8 MiB including the size header.
	packets.input_buffer_max_size = (8 << 20) - 4
	if listener.listen(0, args[1]) != OK or control.connect_to_host("127.0.0.1", args[0].to_int()) != OK:
		printerr("Could not start the mobile debugger transport")
		quit(1)

func send(message: Array) -> void:
	if control.put_data((JSON.stringify(message, "", false, true) + "\n").to_utf8_buffer()) != OK:
		quit(1)

func scalar(value: Variant) -> Variant:
	if value is Dictionary and value.has("double"):
		return String(value.double).hex_decode().decode_double(0)
	return value

func decode_path(path: Array) -> void:
	for i in path.size():
		if path[i] is float and path[i] == floor(path[i]):
			path[i] = int(path[i])
		elif path[i] is Dictionary and path[i].has("integer"):
			path[i] = String(path[i].integer).to_int()
		elif path[i] is Dictionary:
			var call_args: Array = path[i].args
			for j in call_args.size():
				call_args[j] = scalar(call_args[j])

func receive_commands() -> void:
	var available := control.get_available_bytes()
	if available == 0:
		return
	var read := control.get_data(available)
	if read[0] != OK:
		quit(1)
		return
	input.append_array(read[1])
	var end := input.find(10)
	while end >= 0:
		var message: Array = JSON.parse_string(input.slice(0, end).get_string_from_utf8())
		input = input.slice(end + 1)
		var args: Array = message[2]
		if message[0] == "breakpoint":
			args[1] = int(args[1])
		elif message[0] == "get_stack_frame_vars":
			args[0] = int(args[0])
		elif message[0] == "kas3_inspect:request":
			var request: Dictionary = args[0]
			# JSON decodes numbers as doubles. Restore types used for frames and array indices.
			for key in ["id", "frame", "stop", "start", "count"]:
				if request.has(key):
					request[key] = int(request[key])
			if request.has("value"):
				if request.value is Dictionary and request.value.has("path"):
					decode_path(request.value.path)
				else:
					request.value = scalar(request.value)
			decode_path(request.path)
		if game and packets.put_var([message[0], int(message[1]), args]) != OK:
			printerr("Could not send a debugger command to the game")
			quit(1)
		end = input.find(10)

func variable(name: String, value: Variant, budget: Array, depth: int) -> Dictionary:
	var item := {"name": name, "type": type_string(typeof(value))}
	var indexed := value is Array or typeof(value) >= TYPE_PACKED_BYTE_ARRAY
	if indexed or value is Dictionary:
		item.value = "%s (%d)" % [item.type, value.size()]
		var children := []
		# The game can send deeply nested or cyclic values. Bound each preview's work.
		if depth < 8:
			for key: Variant in (value.size() if indexed else value):
				if budget[0] <= 0:
					break
				budget[0] -= 1
				children.append(variable(str(key), value[key], budget, depth + 1))
		item.children = children
	else:
		item.value = str(value)
	return item

func handle(message: Array) -> void:
	var command: String = message[0]
	var data: Array = message[2]
	match command:
		"debug_enter", "debug_exit", "stack_dump", "stack_frame_vars", "output", "kas3_inspect:ready":
			send([command, message[1], data])
		"kas3_inspect:result":
			# Legacy games can return arbitrary Variant keys. Preserve their types before JSON converts them.
			for row: Dictionary in data[0].get("variables", []):
				if row.has("key"):
					if row.key is int:
						row.integerKey = str(row.key)
					elif not row.key is String:
						row.unsupportedKey = type_string(typeof(row.key))
						row.erase("key")
			send([command, message[1], data])
		"stack_frame_var":
			# Serialize the presentation before JSON loses Godot's Variant types and integer precision.
			send([command, message[1], [data[1], variable(str(data[0]), data[3], [256], 0)]])

func _process(_delta: float) -> bool:
	control.poll()
	if control.get_status() == StreamPeerTCP.STATUS_CONNECTING:
		return false
	if control.get_status() != StreamPeerTCP.STATUS_CONNECTED:
		quit(1)
		return false
	if not ready:
		ready = true
		control.set_no_delay(true)
		send(["listening", 0, [listener.get_local_port()]])
	if not game and listener.is_connection_available():
		game = listener.take_connection()
		game.set_no_delay(true)
		packets.stream_peer = game
		listener.stop()
		send(["connected", 0, []])
	receive_commands()
	if game:
		game.poll()
		for _packet in packets.get_available_packet_count():
			var message: Variant = packets.get_var(false)
			if message is Array and message.size() == 3:
				handle(message)
		if game.get_status() != StreamPeerTCP.STATUS_CONNECTED:
			send(["disconnected", 0, []])
			quit()
	return false
