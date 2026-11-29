package {
	import kumikae.concurrent.Worker;

	public class WorkerMailbox {
		private var received:int;
		private var checksum:uint;

		public function WorkerMailbox() {
			var worker:Worker.<uint,uint> = new Worker.<uint,uint>(Mixer, reply, failed);
			for (var i:uint = 1; i <= 128; i++) worker.post(i);
			worker.close();
			while (received < 128) worker.drain();
			trace(checksum);
		}

		private function reply(id:uint, value:uint):void {
			if (id != ++received) throw new Error("Message order changed");
			checksum += value;
		}

		private function failed(id:uint, message:String):void { throw new Error(message); }
	}
}

interface Mixing { function onMessage(input:uint):uint; }

class Mixer implements Mixing {
	private var state:uint = 1;
	public function onMessage(input:uint):uint {
		var x:uint = state ^ input;
		for (var i:int = 0; i < 8192; ++i) {
			x ^= x << 13;
			x ^= x >>> 17;
			x ^= x << 5;
		}
		return state = x;
	}
}
