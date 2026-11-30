package {
	public class async_first_resume {
		private var calls:int;
		private var parent:Task;
		private var completed:Boolean;
		public function async_first_resume() { parent = run(); }
		private async function value(n:int, pause:Boolean):int {
			var offset:int = ++calls;
			if (pause) await Task.delay(0);
			if (n < 0) throw new Error("negative");
			return n + offset;
		}
		private async function scoped():int {
			var local:Task = later();
			return 3;
		}
		private async function later():void {
			await Task.delay(0);
			completed = true;
		}
		private async function keep(v:Vector.<int>, pause:Boolean):Vector.<int> {
			if (pause) await Task.delay(0);
			return v;
		}
		private async function guarded(pause:Boolean):String {
			if (!pause) return "ready";
			try { await Task.delay(0); throw new Error("caught"); }
			catch (e:Error) { return e.message; }
			finally { trace("finally"); }
		}
		private async function stop():int {
			parent.cancel();
			return 7;
		}
		private async function run():void {
			trace(await value(10, false), calls);
			trace(await value(20, true), calls);
			try { await value(-1, false); }
			catch (e:Error) {
				var text:String = e.getStackTrace();
				trace(e.message, calls, text.indexOf("at async_first_resume/value()") >= 0,
					text.indexOf("awaited at async_first_resume/run()") >= 0);
			}
			var a:Task.<int> = value(40, false), b:Task.<int> = value(50, false);
			trace(a !== b, await a, await b, calls);
			trace(await scoped());
			await Task.delay(0.001);
			trace("scoped", completed);
			var vector:Vector.<int> = new <int>[1];
			trace(await keep(vector, false) === vector, await keep(vector, true) === vector, await keep(null, false) === null);
			trace(await guarded(false), await guarded(true));
			var exact:FinalReader = new FinalReader();
			var virtualReader:BaseReader = exact;
			trace("dispatch", await exact.fixed(2), await exact.baseValue(2), await virtualReader.value(2));
			try { await stop(); }
			catch (c:Cancelled) { trace("cancelled at await"); }
		}
	}
}

class BaseReader {
	public async function value(n:int):int { return n + 1; }
	public final async function fixed(n:int):int {
		await Task.delay(0);
		return n + 3;
	}
}
final class FinalReader extends BaseReader {
	override public async function value(n:int):int { return n + 10; }
	public async function baseValue(n:int):int { return await super.value(n); }
}
