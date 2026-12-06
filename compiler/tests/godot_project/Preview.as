package {
	import godot.Node2D;

	[Tool]
	public class Preview extends Node2D {
		public function Preview() {
			name = "AS3Preview";
		}

		override public function _ready():void {
			rotation = 1.0;
		}
	}
}
