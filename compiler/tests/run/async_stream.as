package {
	public class async_stream {
		private async function numbers(first:int):Stream.<int> {
			trace("start", first);
			try {
				yield first;
				await Task.delay(0);
				yield first + 1;
				trace("past last");
			} finally {
				trace("cleanup starts");
				await Task.delay(0);
				trace("cleanup ends");
			}
		}
		private async function read():void {
			var pending:Stream.<int> = numbers(4);
			trace("constructed");
			for each await (var x:int in pending) {
				trace("got", x);
				if (x == 5) break;
			}
			trace("after close");
		}
		public function async_stream() {
			read();
			trace("returned");
		}
	}
}
