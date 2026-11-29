package {
	public class SignalStream extends AsCase {
		private var readers:Vector.<SignalReader> = new Vector.<SignalReader>();
		override public function setup():void {
			for (var i:int = 0; i < 2000; ++i) {
				var reader:SignalReader = new SignalReader();
				readers.push(reader);
				reader.listen(pulse);
			}
		}
		override protected async function measure():Number {
			pulse.emit();
			var sum:int = 0;
			for each (var reader:SignalReader in readers) sum += reader.take();
			return sum;
		}
	}
}
import godot.Signal;
class SignalReader {
	private var hits:int;
	public async function listen(s:Signal):void {
		for each await (var n:* in s) ++hits;
	}
	public function take():int { var count:int = hits; hits = 0; return count; }
}
