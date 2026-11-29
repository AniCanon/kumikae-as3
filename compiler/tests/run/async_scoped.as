package {
	public class async_scoped {
		private var saved:Task;
		private var captures:Function;
		private var status:Object = {};
		private async function child(name:String, wait:Number):void {
			try { await Task.delay(wait); status[name] = "completed"; }
			catch (e:Cancelled) { status[name] = "cancelled"; }
		}
		private function keep(t:Task):void { saved = t; }
		private async function returned():Task {
			var result:Task = child("returned", 0.003);
			return result;
		}
		private async function collect(borrowed:Task):void {
			var mine:Task = child("local", 0.01);
			var alias:Task = mine;
			var external:Task = borrowed;
			var localField:Task = child("field", 0.003);
			saved = localField;
			var argument:Task = child("argument", 0.003);
			keep(argument);
			child("detached", 0.003);
			var captured:Task = child("captured", 0.003);
			captures = function():Task { return captured; };
			throw new Error("end scope");
		}
		private async function cancelMe():void {
			var sibling:Task = child("sibling", 0.01);
			await Task.delay(0.01);
		}
		private async function run():void {
			var caller:Task = child("borrowed", 0.003);
			try { await collect(caller); } catch (e:Error) { trace("caught"); }
			var cancel:Task = cancelMe();
			cancel.cancel();
			try { await cancel; } catch (e2:Cancelled) { trace("parent cancelled"); }
			var nested:Task = await returned();
			await nested;
			await caller;
			await Task.delay(0.02);
			trace("local", status["local"], "sibling", status["sibling"]);
			trace("field", status["field"], "argument", status["argument"], "detached", status["detached"]);
			trace("borrowed", status["borrowed"], "returned", status["returned"], "captured", status["captured"]);
		}
		public function async_scoped() { run(); }
	}
}
