package {
	public class PrimitiveRelay {
		public function PrimitiveRelay() {
			var t:Task = fail();
			observe(t);
			relay(t);
			replace(t);
		}
		private async function fail():void {
			await Task.delay(0);
			throw "same";
		}
		private async function observe(t:Task):void {
			try { await t; } catch (v:*) { trace("observed", v); }
		}
		private async function relay(t:Task):void {
			try { await t; }
			finally { try { throw 7; } catch (n:*) { trace("finally", n); } }
		}
		private async function replace(t:Task):void {
			try { await t; } catch (v:*) {}
			throw "same";
		}
	}
}
