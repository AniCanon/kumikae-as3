package {
	import kumikae.concurrent.Parallel;
	public class ParallelSaxpy extends AsCase {
		private var x:Vector.<Number> = new Vector.<Number>(1000000);
		private var y:Vector.<Number> = new Vector.<Number>(1000000);
		override public function prepare():void {
			for (var i:int = 0; i < x.length; ++i) { x[i] = i * 0.5; y[i] = i; }
		}
		override protected async function measure():Number {
			var a:Vector.<Number> = x;
			var b:Vector.<Number> = y;
			Parallel.each(a.length, function(i:int):void { b[i] = 2 * a[i] + b[i]; });
			return b[0] + b[500000] + b[999999];
		}
	}
}
