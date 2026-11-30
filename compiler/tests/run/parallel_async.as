package {
	import kumikae.concurrent.Parallel;
	public class parallel_async {
		public function parallel_async() { run(); }
		private async function run():void {
			var x:Vector.<Number> = new <Number>[2, 3, 4, 5];
			var y:Vector.<Number> = new <Number>[7, 8, 9, 10];
			var alias:Vector.<Number> = y;
			var gain:Number = 2;
			var pending:Task = Parallel.eachAsync(3, function(i:int):void { y[i] = gain * x[i] + alias[i] + i; });
			trace("submitted", y.join(","));
			gain = 8; x[0] = 20; y[3] = 73;
			await pending;
			trace("done", y.join(","));
			pending = Parallel.eachAsync(3, function(i:int):void { y[i] = 17; });
			y[2] = 99;
			try { await pending; } catch (conflict:Error) { trace("conflict", y.join(",")); }
			pending = Parallel.eachAsync(3, function(i:int):void { y[i] = 22; });
			pending.cancel();
			try { await pending; } catch (cancelled:Cancelled) { trace("cancel", y.join(",")); }
			var ints:Vector.<int> = new <int>[1, 2, 3, 4];
			await Parallel.eachAsync(4, function(i:int):void { if (i % 2 == 0) ints[i] += i + 1; });
			trace("indexed", ints.join(","));
			var short:Vector.<int> = new <int>[1, 2];
			try { await Parallel.eachAsync(4, function(i:int):void { ints[i] = 31; short[i] = i; }); }
			catch (range:Error) { trace("range rollback", ints.join(","), short.join(",")); }
			await Parallel.eachAsync(0, function(i:int):void { y[i] = 0; });
			pending = Parallel.eachAsync(2, function(i:int):void { y[i] = -1; });
			y.length = 1;
			try { await pending; } catch (resize:Error) { trace("resize", y.join(",")); }
		}
	}
}
