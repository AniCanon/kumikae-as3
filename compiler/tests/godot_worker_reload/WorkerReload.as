package {
	import godot.Node;
	import kumikae.concurrent.Worker;
	public class WorkerReload extends Node {
		private var worker:Worker.<int,int>;
		public var log:String = "";
		public function open():void { worker = new Worker.<int,int>(Counter, reply, failed); }
		public function send(n:int):uint { return worker.post(n); }
		public function close():void { worker.close(); }
		private function reply(id:uint, n:int):void { log += "v1/" + id + "/" + n + " "; }
		private function failed(id:uint, error:String):void { log += "error/" + id + " "; }
	}
}
interface Counts { function onMessage(n:int):int; }
class Counter implements Counts {
	private var total:int = 10;
	public function onMessage(n:int):int {
		if (n < 0) throw new Error("negative");
		return total += n * 1;
	}
}
