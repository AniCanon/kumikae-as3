package {
	import godot.Node;
	import godot.Signal;
	import kumikae.concurrent.Worker;
	import kumikae.concurrent.AtomicInt;

	public class NativeEdit extends Node {
		private var box:EditBox;
		private var gate:AtomicInt;
		public var jobValue:int;
		public var cancelledJobs:int;
		private var worker:Worker.<int,int>;
		private var value:int = 2;
		private static var shared:int = 4;
		private static var keep:*;
		private var first:Function;
		private var second:Function;
		public var replies:String = "";
		public var waited:int;
		public function bootstrap():void {
			keep = new LiveOnlyInStatic();
			box = new EditBox(4);
			value = 8;
			shared = 12;
			worker = new Worker.<int,int>(Accumulator, reply, failed);
		}
		public function post(n:int):uint { return worker.post(n); }
		public function edits():int { return value + shared + 1; }
		public function boxValue():int { return box.value; }
		private static function gated(cell:AtomicInt):int {
			while (cell.load() == 0) {}
			return 17;
		}
		private async function runJob():void {
			try { jobValue = await Task.run(gated, gate); }
			catch (cancelled:Cancelled) { cancelledJobs++; }
		}
		public function releaseJob():void { gate.store(1); }
		public function prepare(s:Signal):void {
			gate = new AtomicInt();
			runJob();
			first = function():int { return 1; };
			second = function():int { return 2; };
			wait(s);
		}
		private async function wait(s:Signal):void { waited = int(await s); }
		public function result():int { return edits() + int(first()) * 10 + int(second()) + waited; }
		private function reply(id:uint, n:int):void { replies += id + "/" + n + " "; }
		private function failed(id:uint, error:String):void { replies += "error " + error; }
	}
}
interface Adds { function onMessage(n:int):int; }
class Accumulator implements Adds {
	private var sum:int = 10;
	private var calls:kumikae.concurrent.AtomicInt = new kumikae.concurrent.AtomicInt();
	public function onMessage(n:int):int {
		calls.add(1);
		return sum += n * 1;
	}
}
class EditBox {
	public var value:int;
	public function EditBox(n:int) { value = n + 20; }
}
class LiveOnlyInStatic {}
