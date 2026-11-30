package {
	public class OptionalAwait {
		private var completed:int;
		public function OptionalAwait() { measure(); }

		private async function score(input:int, wait:Boolean, bias:int = 3):int {
			try {
				if (wait) await Task.delay(0);
				return input + bias;
			} finally {
				++completed;
			}
		}

		private async function measure():void {
			var checksum:int = 0;
			for (var i:int = 0; i < 200000; i++) {
				checksum += await score(i & 255, (i & 2047) == 0);
			}
			trace(checksum, completed);
		}
	}
}
