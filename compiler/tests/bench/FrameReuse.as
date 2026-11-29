package {
	public class FrameReuse {
		public function FrameReuse() { run(); }
		public async function score(input:int, wait:Boolean):int {
			var bias:int = input & 7;
			if (wait) await Task.delay(0);
			return input + bias;
		}
		private async function run():void {
			var checksum:int = 0;
			for (var i:int = 0; i < 200000; i++) {
				var task:Task.<int> = score(i & 255, (i & 2047) == 0);
				checksum += await task;
			}
			trace(checksum);
		}
	}
}
