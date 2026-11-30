package {
	import godot.Node;
	import kumikae.concurrent.AtomicInt;
	public class JobReload extends Node {
		private static var keep:*;
		private var cell:AtomicInt;
		public var result:int;
		public function startJob():void {
			keep = new OnlyInJobStatic();
			cell = new AtomicInt();
			result = 0;
			watch();
		}
		private static function gated(gate:AtomicInt):int {
			gate.store(1);
			while (gate.load() == 1) {}
			return 17;
		}
		private async function watch():void {
			try { result = await Task.run(gated, cell); }
			catch (c:Cancelled) { result = -1; }
		}
		public function entered():Boolean { return cell.load() == 1; }
		public function releaseJob():void { cell.store(2); }
		public function version():int { return 1; }
	}
}
class OnlyInJobStatic {}
