package {
	public class task_results_order {
		private async function now(x:int):int { return x; }
		private async function later(x:int):int {
			try { await Task.delay(0); return x; }
			finally { trace("finished", x); }
		}
		private async function read():void {
			var a:Task.<int> = now(1);
			var b:Task.<int> = now(2);
			var v:Vector.<Task.<int>> = new <Task.<int>>[b, later(3), a, b];
			trace("already settled winner", await Task.any(v));
			var results:Stream.<int> = Task.results(v);
			v.length = 0;
			for each await (var x:int in results) trace("got", x);
			var left:Task.<int> = later(4);
			for each await (var y:int in Task.results(new <Task.<int>>[left, now(5)])) {
				trace("break", y);
				break;
			}
			try { await left; } catch (e:Cancelled) { trace("cancelled"); }
			trace("done");
		}
		public function task_results_order() { read(); }
	}
}
