package {
	public class async_immediate {
		private var active:Task;
		private function stop():int { active.cancel(); return 4; }
		private async function run():void {
			await Task.delay(0);
			trace(await ready(2));
			try { trace(await ready(stop())); }
			catch (c:Cancelled) { trace("cancelled at await"); }
			await Task.delay(0.001);
			trace("continued");
			var stored:Task.<int> = ready(5);
			var another:Task.<int> = ready(5);
			var tasks:Vector.<Task.<int>> = new <Task.<int>>[another, stored, stored];
			trace(await stored, await stored, stored !== another);
			trace("winner", await Task.any(tasks), (await Task.all(tasks)).join(","));
			trace(await new Derived().value());
		}
		private async function ready(x:int):int { return x * 3; }
		public function async_immediate() { active = run(); }
	}
}
class Base { public async function value():int { return 1; } }
class Derived extends Base { override public async function value():int { return 2; } }
