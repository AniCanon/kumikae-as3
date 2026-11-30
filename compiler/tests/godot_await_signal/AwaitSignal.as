package {
	import godot.*;
	public class AwaitSignal extends Node {
		public var inlineValue:int;
		public var deferredValue:int;
		public var normalized:Boolean;
		public var noArguments:Boolean;
		public var lostEmitter:Boolean;
		public var childName:String;

		public async function watchTimer():void { await Task.delay(0.01); }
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
		public var queued:int;
		public var latest:int;
		public var streamEnded:Boolean;
		public function watchStreams(s:Signal, gate:Signal, gone:Signal):void {
			queueAll(s, gate);
			queueLatest(s, gate);
			untilFreed(gone);
		}
		private async function queueAll(s:Signal, gate:Signal):void {
			for each await (var n:* in s) {
				queued = queued * 10 + int(n);
				if (n == 1) await gate;
				if (n == 3) break;
			}
		}
		private async function queueLatest(s:Signal, gate:Signal):void {
			for each await (var n:* in s.stream(1)) {
				latest = latest * 10 + int(n);
				if (n == 1) await gate;
				if (n == 3) break;
			}
		}
		private async function untilFreed(s:Signal):void {
			for each await (var n:* in s) { }
			streamEnded = true;
		}
		public function watchChild():void { nextChild(); }
		private async function nextChild():void {
			var child:Node = await childEnteredTree;
			childName = child.name;
		}
		public async function debugFailure():void {
			await Task.delay(0);
			throw new Error("unobserved async test failure");
		}
		public var foreignLost:Boolean;
		public async function watchForeignCancel(s:Signal):void {
			try { await s; } catch (stopped:Cancelled) { foreignLost = true; }
		}
		public var engineResults:Boolean;
		private static async function vector(value:Vector2, pause:Boolean = false):Vector2 {
			if (pause) await Task.delay(0);
			return value;
		}
		private static async function sameNode(value:Node):Node { return value; }
		public async function checkEngineResults():void {
			var fast:Vector2 = await vector(new Vector2(12, 3));
			var later:Vector2 = await vector(fast, true);
			var node:Node = getParent();
			engineResults = (await sameNode(node)) === node && (await sameNode(null)) === null
					&& later.x == 12 && later.y == 3;
		}
		public var orderedBursts:int;
		public async function readBurst(source:Signal, gate:Signal, capacity:int, total:int):void {
			var next:int = capacity > 0 ? total - capacity : 0;
			for each await (var value:* in source.stream(capacity)) {
				if (value == -1) { await gate; continue; }
				if (value != next) return;
				if (++next == total) { ++orderedBursts; break; }
			}
		}

	}
}
