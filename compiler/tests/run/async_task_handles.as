package {
	public class async_task_handles {
		public function async_task_handles() { check(); }
		private async function work():Task { await Task.delay(0); return null; }
		private async function begin():Task { return work(); }
		private async function number(n:int):int { return n; }
		private function take(t:Task):Task { return t; }
		private async function check():void {
			var direct:Task = await begin();
			var outer:Task.<Task> = begin();
			var stored:Task = await outer;
			trace("handles", direct != null, stored != null);
			var original:Task.<int> = number(3);
			var any:* = original;
			var erased:Task = any;
			trace("erased", erased === original);
			trace("tests", any is Task, original is Task, any is Task.<int>, any is Task.<String>);
			trace("casts", (any as Task) === original, (original as Task) === original, (any as Task.<String>) == null);
			for each (var item:Task in [original, Task.delay(0)]) await item;
			var f:Function = take;
			trace("callback", f(original) === original);
		}
	}
}
