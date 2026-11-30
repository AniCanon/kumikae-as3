package {
	import godot.Node;
	import kumikae.concurrent.Parallel;
	public class ParallelWeb extends Node {
		public var running:Boolean;
		public var finished:Boolean;
		public var valid:Boolean;
		public var capacity:int;
		public async function start():void {
			const count:int = 160000;
			var x:Vector.<Number> = new Vector.<Number>(count);
			var y:Vector.<Number> = new Vector.<Number>(count);
			for (var i:int = 0; i < count; ++i) { x[i] = i; y[i] = 3; }
			capacity = Task.workers;
			await Parallel.eachAsync(4, function(i:int):void { y[i] = 3; });
			running = true;
			await Parallel.eachAsync(count, function(i:int):void {
				if (i % 2 == 0) y[i] = 2 * x[i] + y[i];
				else y[i] = x[i] - y[i];
			});
			running = false;
			valid = true;
			for (i = 0; i < count; ++i) if (y[i] != (i % 2 == 0 ? 2 * i + 3 : i - 3)) valid = false;
			finished = true;
		}
	}
}
