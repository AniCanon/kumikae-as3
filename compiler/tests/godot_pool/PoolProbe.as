package {
	import godot.Node;
	import kumikae.concurrent.AtomicInt;
	import kumikae.concurrent.Parallel;

	public class PoolProbe extends Node {
		private var marker:AtomicInt = new AtomicInt();
		public var workers:int;
		public var result:int;
		public var recovered:Boolean;
		private var gate:AtomicInt = new AtomicInt();
		private var spinning:Task.<int>;

		private static function work(marker:AtomicInt):int {
			marker.store(1);
			return 42;
		}
		public function start():void {
			workers = Task.workers;
			run();
		}
		private async function run():void { result = await Task.run(work, marker); }
		private static function spin(gate:AtomicInt):int {
			gate.store(1);
			while (true) {}
			return 0;
		}
		private static function follow():int { return 17; }
		public function startSpin():void { spinning = Task.run(spin, gate); observeSpin(); }
		public function enteredSpin():int { return gate.load(); }
		public function cancelSpin():void { spinning.cancel(); }
		private async function observeSpin():void {
			try { await spinning; }
			catch (cancelled:Cancelled) { recovered = (await Task.run(follow)) == 17; }
		}
		public function started():int { return marker.load(); }
		public function parallel():int {
			var values:Vector.<int> = new Vector.<int>(8);
			Parallel.each(values.length, function(i:int):void { values[i] = 2 * i; });
			return values[7];
		}
	}
}
