package {
	public class async_scoped {
		private var saved:Task;
		private async function child(name:String, wait:Number):void {
			try { await Task.delay(wait); trace(name, "completed"); }
			catch (e:Cancelled) { trace(name, "cancelled"); }
		}
		private function keep(t:Task):void { saved = t; }
		private async function collect(borrowed:Task):void {
			var mine:Task = child("local", 0.01);
			var alias:Task = mine;
			var external:Task = borrowed;
			var localField:Task = child("field", 0.003);
			saved = localField;
			var argument:Task = child("argument", 0.003);
			keep(argument);
			child("detached", 0.003);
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
			await caller;
		}
		public function async_scoped() { run(); }
	}
}
