package {
	public class async_await_dispatch {
		private var side:int = 0;
		private function arg():int { ++side; return side; }
		private async function run():void {
			const left:IFetch = new First();
			const right:IFetch = new Second();
			trace(await left.fetch(arg()), await right.fetch(arg()));
			trace(await inherited(new Inherited()), await through(new First()), await through(new Second()));
			var selected:IFetch = new First();
			var switchTarget:Function = function():void { selected = new Second(); };
			switchTarget();
			trace(await selected.fetch(arg()));
			var moved:IFetch = new First();
			for each (moved in new <IFetch>[new Second()]) {}
			trace(await moved.fetch(arg()));
			var inspected:IFetch = new ArgumentCount();
			trace("arguments", await through(inspected));
			try { trace(await through(new Broken())); }
			catch (problem:Error) {
				var stack:String = problem.getStackTrace();
				trace("failure", stack.indexOf("Broken/fetch()") >= 0, stack.indexOf("awaited at") >= 0);
			}
			var missing:IFetch;
			try { trace(await through(missing)); }
			catch (empty:TypeError) { trace("polymorphic null", empty.errorID, side); }
			var absent:Only;
			try { trace(await absent.read(arg())); }
			catch (e:TypeError) { trace("null", e.errorID, side); }
		}
		private async function through(value:IFetch):int { return await value.fetch(arg()); }
		private async function inherited(value:Only):int { return await value.read(arg()); }
		public function async_await_dispatch() { run(); }
	}
}
interface IFetch { async function fetch(x:int):int; }
class First implements IFetch {
	public async function fetch(x:int):int { return x + 10; }
}
class Second extends First {
	override public async function fetch(x:int):int { await Task.delay(0); return x + 20; }
}
class Only { public async function read(x:int):int { return x + 30; } }
class Inherited extends Only {}
class ArgumentCount extends First {
	override public async function fetch(x:int):int { return arguments.length; }
}
class Broken extends First {
	override public async function fetch(x:int):int { throw new Error("dispatch failure"); }
}
