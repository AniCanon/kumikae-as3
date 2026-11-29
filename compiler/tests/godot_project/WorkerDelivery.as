package {
	import godot.*;
	import kumikae.concurrent.Worker;

	public class WorkerDelivery extends Node {
		private var worker:Worker.<WorkerPacket,WorkerPacket>;
		private var sent:WorkerPacket;
		public var replies:int;
		public var failures:int;
		public var failedID:uint;
		public var replyID:uint;
		public var firstID:uint;
		public var secondID:uint;
		public var errorTrace:String;
		public var copied:Boolean;
		public var closed:Boolean;
		public var jobResult:int;
		public var jobError:Boolean;

		private static function sum(a:int, b:int):int {
			if (a < 0) throw new Error("job fixture failure");
			return a + b;
		}

		private async function checkJobs():void {
			try { await Task.run(sum, -1, 1); }
			catch (e:Error) { jobError = e.message.indexOf("job fixture failure") >= 0; }
			jobResult = await Task.run(sum, 17, 25);
		}

		public function startWork():void {
			worker = new Worker.<WorkerPacket,WorkerPacket>(MailboxHandler, receive, fail);
			firstID = worker.post(new WorkerPacket(-1));
			checkJobs();
		}

		private function fail(id:uint, trace:String):void {
			failures++;
			failedID = id;
			errorTrace = trace;
			if (failures != 1 || id != firstID) return;
			sent = new WorkerPacket(7);
			secondID = worker.post(sent);
			sent.values[0] = 99;
			worker.close();
			try {
				worker.post(sent);
			} catch (e:Error) {
				closed = true;
			}
		}

		private function receive(id:uint, value:WorkerPacket):void {
			replies++;
			replyID = id;
			copied = value !== sent && value.values === value.alias && value.values !== sent.values
					&& sent.values[0] == 99 && value.values[0] == 207;
		}
	}
}

interface MailboxContract {
	function onMessage(packet:WorkerPacket):WorkerPacket;
}

class WorkerPacket {
	public var values:Vector.<int>;
	public var alias:Vector.<int>;

	public function WorkerPacket(value:int) {
		values = new <int>[value];
		alias = values;
	}
}

class MailboxHandler implements MailboxContract {
	private var attempts:int;

	public function onMessage(packet:WorkerPacket):WorkerPacket {
		++attempts;
		if (packet.values[0] < 0) failRequest();
		packet.values[0] += 100 * attempts;
		return packet;
	}

	private function failRequest():void {
		throw new Error("worker fixture failure");
	}
}
