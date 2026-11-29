package {
	import kumikae.concurrent.AtomicInt;
	import kumikae.concurrent.Worker;

	public class worker_shutdown {
		public function worker_shutdown() {
			var entered:AtomicInt = new AtomicInt();
			var worker:Worker.<AtomicInt,int> = new Worker.<AtomicInt,int>(Spinner, reply, failed);
			worker.post(entered);
			while (!entered.load()) {}
			trace("handler entered");
			// Exiting the host must interrupt and join this live handler.
		}
		private function reply(id:uint, value:int):void { throw new Error("Unexpected reply"); }
		private function failed(id:uint, message:String):void { throw new Error(message); }
	}
}

import kumikae.concurrent.AtomicInt;
interface Handler { function onMessage(entered:AtomicInt):int; }
class Spinner implements Handler {
	public function onMessage(entered:AtomicInt):int {
		entered.store(1);
		while (entered.load()) {}
		return 0;
	}
}
