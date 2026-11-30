package {
	import godot.*;
	import kumikae.concurrent.Worker;
	import kumikae.concurrent.AtomicInt;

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
		public var hasImage:Boolean;
		public var hasSharedCells:Boolean;
		public var transferChecked:Boolean;
		[Signal] public var packetReceived:Signal;
		public var signalChecked:Boolean;
		private var observed:int;
		private var shared:AtomicInt;

		private static function readCounter(counter:AtomicInt):int { return counter.load(); }
		private static function increment(counter:AtomicInt):int {
			for (var i:int = 0; i < 128; ++i) counter.add(1);
			return 128;
		}
		private static function waitForCancellation(counter:AtomicInt):int {
			counter.store(1);
			while (counter.load() == 1) {}
			return 0;
		}
		private async function checkCancelledJob():Boolean {
			if (Task.workers == 0) return true;
			var counter:AtomicInt = new AtomicInt();
			var job:Task.<int> = Task.run(waitForCancellation, counter);
			for (var i:int = 0; i < 120 && counter.load() == 0; ++i) await Task.delay(0.01);
			job.cancel();
			try { await job; }
			catch (c:Cancelled) {
				return counter.compareExchange(1, 19) == 1 && (await Task.run(readCounter, counter)) == 19;
			}
			return false;
		}
		private static function makeCounter():AtomicInt { return new AtomicInt(11); }
		private static function invalidResult():Array { return [new AtomicInt(), function():void {}]; }

		private static function sum(a:int, b:int):int {
			if (a < 0) throw new Error("job fixture failure");
			return a + b;
		}

		private async function checkJobs():void {
			hasImage = Task.supportsWorkerType("Image");
			hasSharedCells = Task.supportsWorkerType("AtomicInt");
			if (hasSharedCells) {
				var nativeCell:AtomicInt = await Task.run(makeCounter);
				var jobs:Vector.<Task.<int>> = new <Task.<int>>[Task.run(increment, nativeCell), Task.run(increment, nativeCell)];
				await Task.all(jobs);
				transferChecked = nativeCell.compareExchange(267, 13) == 267 && (await Task.run(readCounter, nativeCell)) == 13 && await checkCancelledJob();
			} else {
				var refusedPost:Boolean;
				try { await Task.run(readCounter, new AtomicInt()); }
				catch (send:Error) { refusedPost = send.message.indexOf("requires shared memory") >= 0; }
				try { await Task.run(makeCounter); }
				catch (reply:Error) { transferChecked = refusedPost && reply.message.indexOf("requires shared memory") >= 0; }
			}
			var invalidRejected:Boolean;
			try { await Task.run(invalidResult); }
			catch (bad:Error) { invalidRejected = bad.message.indexOf("Cannot transfer the job result.") >= 0; }
			transferChecked = transferChecked && invalidRejected;
			try { await Task.run(sum, -1, 1); }
			catch (e:Error) { jobError = e.message.indexOf("job fixture failure") >= 0; }
			jobResult = await Task.run(sum, 17, 25);
		}

		private async function replyValues():Stream.<int> {
			yield int(await packetReceived);
		}

		private async function observeReply():void {
			for each await (var value:int in replyValues()) observed = value;
		}

		public function startWork():void {
			observeReply();
			worker = new Worker.<WorkerPacket,WorkerPacket>(MailboxHandler, receive, fail);
			var first:WorkerPacket = new WorkerPacket(-1);
			if (Task.supportsWorkerType("AtomicInt")) {
				shared = new AtomicInt(5);
				first.setCounter(shared);
			}
			firstID = worker.post(first);
			checkJobs();
		}

		private function fail(id:uint, trace:String):void {
			failures++;
			failedID = id;
			errorTrace = trace;
			if (failures != 1 || id != firstID) return;
			sent = new WorkerPacket(7);
			if (shared != null && shared.load() == 6) sent.setCounter(shared);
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
			if (shared != null) copied = copied && value.counter != null && value.counter === value.counters[0]
					&& value.counter.compareExchange(7, 23) == 7 && shared.load() == 23;
			packetReceived.emit(value.values[0]);
			signalChecked = observed == 207;
		}
	}
}

interface MailboxContract {
	function onMessage(packet:WorkerPacket):WorkerPacket;
}

class WorkerPacket {
	public var values:Vector.<int>;
	public var alias:Vector.<int>;
	public var counter:kumikae.concurrent.AtomicInt;
	public var counters:Vector.<kumikae.concurrent.AtomicInt>;
	public function setCounter(value:kumikae.concurrent.AtomicInt):void {
		counter = value;
		counters = new <kumikae.concurrent.AtomicInt>[value];
	}

	public function WorkerPacket(value:int) {
		values = new <int>[value];
		alias = values;
	}
}

class MailboxHandler implements MailboxContract {
	private var attempts:int;

	public function onMessage(packet:WorkerPacket):WorkerPacket {
		++attempts;
		if (packet.counter != null) {
			if (packet.counter !== packet.counters[0]) throw new Error("worker counter alias lost");
			packet.counters[0].add(1);
		}
		if (packet.values[0] < 0) failRequest();
		packet.values[0] += 100 * attempts;
		return packet;
	}

	private function failRequest():void {
		throw new Error("worker fixture failure");
	}
}
