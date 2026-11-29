package {
	import godot.Signal;
	public class AwaitSignal extends AsCase {
		private var readers:Vector.<Listener> = new Vector.<Listener>();
		override public function setup():void {
			for (var i:int = 0; i < 2000; ++i) readers.push(new Listener());
		}
		override protected async function measure():Number {
			var listener:Listener;
			for each (listener in readers) listener.once(pulse);
			pulse.emit();
			var sum:int = 0;
			for each (listener in readers) sum += listener.take();
			return sum;
		}
	}
}
import godot.Signal;
class Listener {
	private var hits:int;
	public async function once(s:Signal):void { await s; ++hits; }
	public function take():int { var count:int = hits; hits = 0; return count; }
}
