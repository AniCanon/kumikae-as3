package {
	import kumikae.concurrent.Worker;

	public class worker_fallback {
		private var completed:int;
		public function worker_fallback() {
			var worker:Worker.<int,int> = new Worker.<int,int>(Counter, reply, failed);
			worker.post(6);
			worker.post(7);
			worker.close();
			while (completed < 2) worker.drain();
		}
		private function reply(id:uint, value:int):void { ++completed; trace(id, value); }
		private function failed(id:uint, message:String):void { throw new Error(message); }
	}
}

interface Handler { function onMessage(value:int):int; }

class Counter implements Handler {
	private var total:int;
	public function Counter() { total = "seed".indexOf("d"); }
	public function onMessage(value:int):int { return total += value; }
}
