package {
	import godot.*;
	public class AwaitSignal extends Node {
		public var inlineValue:int;
		public var deferredValue:int;
		public var normalized:Boolean;
		public var noArguments:Boolean;
		public var lostEmitter:Boolean;
		public var childName:String;

		public function watch(which:String, s:Signal):void {
			waitFor(which, s);
		}
		private async function waitFor(which:String, s:Signal):void {
			try {
				var value:* = await s;
				if (which == "inline") inlineValue = int(value);
				if (which == "deferred") deferredValue = int(value);
				if (which == "empty") noArguments = value === null;
				if (which == "many") {
					normalized = value is Array && value.length == 2 && value[0] == 9 && value[1] == "ok";
				}
			} catch (stopped:Cancelled) {
				lostEmitter = which == "cancel";
			}
		}
		public function watchChild():void { nextChild(); }
		private async function nextChild():void {
			var child:Node = await childEnteredTree;
			childName = child.name;
		}
	}
}
