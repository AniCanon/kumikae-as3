extends Node

@onready var game = $Game
var frame := 0

func _ready() -> void:
	game.start()

func _process(_delta: float) -> void:
	frame += 1
	if game.background == 25 and game.replies == 0:
		print("KAS3_OTHER_FRAME ", frame)
	if game.jobResult == 42 or frame > 1200:
		set_process(false)
		print("KAS3_GAME_DONE ", game.background, " ", game.replies, " ", game.last, " ", game.jobResult)

