package {
	import godot.Node;
	import kumikae.concurrent.AtomicInt;
	import kumikae.concurrent.Parallel;

	public class PoolProbe extends Node {
		private var marker:AtomicInt = new AtomicInt();
		public var workers:int;
		public var result:int;

		private static function work(marker:AtomicInt):int {
			marker.store(1);
			return 42;
		}
		public function start():void {
			workers = Task.workers;
			run();
		}
		private async function run():void { result = await Task.run(work, marker); }
		public function started():int { return marker.load(); }
		public function parallel():int {
			var values:Vector.<int> = new Vector.<int>(8);
			Parallel.each(values.length, function(i:int):void { values[i] = 2 * i; });
			return values[7];
		}
	}
}
