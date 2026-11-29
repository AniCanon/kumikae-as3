package {
	import kumikae.concurrent.Worker;

	public class async_worker_timer {
		private var value:int;
		private var worker:Worker.<int,int>;
		public function async_worker_timer() { poll(); }

		private async function poll():void {
			worker = new Worker.<int,int>(Echo, reply, failed);
			worker.post(21);
			worker.close();
			for (var i:int = 0; value == 0 && i < 200; ++i) await Task.delay(0.005);
			trace(value);
		}

		private function reply(id:uint, result:int):void { value = result; }
		private function failed(id:uint, message:String):void { value = -1; }
	}
}
interface Handler { function onMessage(n:int):int; }
class Echo implements Handler {
	public function onMessage(n:int):int { return 2 * n; }
}
