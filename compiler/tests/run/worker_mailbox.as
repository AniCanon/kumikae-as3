package {
	import kumikae.concurrent.Worker;

	public class worker_mailbox {
		private var completed:int;

		public function worker_mailbox() {
			var worker:Worker.<Request,Vector.<byte>> = new Worker.<Request,Vector.<byte>>(Counter, reply, failed);
			var request:Request = new Request();
			request.next = request;
			request.value = 4;
			worker.post(request);
			request.value = -1;
			worker.post(request);
			request.value = 5;
			worker.post(request);
			worker.close();
			try { worker.post(request); } catch (error:Error) { trace("closed"); }
			for (var i:int = 0; completed < 3 && i < 1000000; i++) worker.drain();
			trace("completed", completed);
		}

		private function reply(id:uint, bytes:Vector.<byte>):void {
			++completed;
			trace("reply", id, bytes.join(","));
		}

		private function failed(id:uint, stack:String):void {
			++completed;
			trace("error", id, stack.indexOf("negative quantity") >= 0, stack.indexOf("Counter/onMessage") >= 0,
					stack.indexOf("worker_mailbox.as:") >= 0);
		}
	}
}

class Request {
	public var value:int;
	public var next:Request;
}

interface Handler {
	function onMessage(request:Request):Vector.<byte>;
}

class Counter implements Handler {
	private var total:int;

	public function onMessage(request:Request):Vector.<byte> {
		if (request.value < 0) throw new Error("negative quantity");
		if (request.next != request) throw new Error("cycle lost");
		total += request.value;
		var reply:Vector.<byte> = new Vector.<byte>(2);
		reply[0] = request.value;
		reply[1] = total;
		return reply;
	}
}
