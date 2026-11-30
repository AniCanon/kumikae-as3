package {
	public class StackFirst {
		public function StackFirst() { run(); }
		private async function score(input:int, wait:Boolean):int {
			var bias:int = input & 7;
			if (wait) await Task.delay(0);
			return input + bias;
		}
		private async function run():void {
			var checksum:int = 0;
			for (var i:int = 0; i < 200000; i++) {
				checksum += await score(i & 255, (i & 2047) == 0);
			}
			trace(checksum);
		}
	}
}
