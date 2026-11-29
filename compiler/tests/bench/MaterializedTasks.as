package {
	public class MaterializedTasks {
		public function MaterializedTasks() { run(); }
		public async function score(n:int):int { return n + 1; }
		private async function run():void {
			var held:Vector.<Task.<int>> = new Vector.<Task.<int>>(64);
			var sum:int = 0;
			for (var batch:int = 0; batch < 3125; ++batch) {
				for (var i:int = 0; i < 64; ++i) held[i] = score(i);
				for (var j:int = 63; j >= 0; --j) sum += await held[j];
			}
			trace(sum);
		}
	}
}
