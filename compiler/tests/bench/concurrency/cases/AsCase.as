package {
	import godot.*;
	public class AsCase extends Node {
		[Signal] public var pulse:Signal;
		protected var complete:Boolean;
		protected var value:Number = 0;
		private var failure:String = "";
		public function setup():void {}
		public function prepare():void {}
		public function begin():void { complete = false; sample(); }
		private async function sample():void {
			try { value = await measure(); }
			catch (e:*) { failure = String(e); }
			complete = true;
		}
		protected async function measure():Number { return 0; }
		public function finished():Boolean { return complete; }
		public function checksum():Number { return value; }
		public function problem():String { return failure; }
	}
}
