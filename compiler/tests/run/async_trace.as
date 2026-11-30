package {
	public class async_trace {
		private var original:Error = new Error("shared");
		private async function fail():void { await Task.delay(0); throw original; }
		private async function first(t:Task):void {
			try { await t; }
			catch (e:Error) {
				trace("first", e === original, e.getStackTrace().indexOf("awaited at async_trace/first()") >= 0);
				throw e;
			}
		}
		private function stack(e:Error):String { return e.getStackTrace(); }
		private async function second(t:Task):void {
			try { await t; }
			catch (e:Error) {
				trace("second", e === original, stack(e).indexOf("awaited at async_trace/second()") >= 0,
					stack(e).indexOf("awaited at async_trace/first()") == -1);
			}
		}
		private async function run():void {
			var t:Task = fail();
			var a:Task = first(t);
			second(t);
			try { await a; }
			catch (e:Error) {
				var traceText:String = stack(e);
				trace("outer", e === original, traceText.indexOf("awaited at async_trace/first()") >= 0,
					traceText.indexOf("awaited at async_trace/run()") >= 0, traceText.indexOf("async_trace.as:24") >= 0);
			}
			await cancelledSite();
		}
		private async function cancelledSite():void {
			var timeout:Task = Task.delay(1);
			timeout.cancel();
			try { await timeout; } catch (c:Cancelled) {
				trace("cancel trace", c.getStackTrace().indexOf("at async_trace/cancelledSite()") >= 0);
			}
		}
		public function async_trace() { run(); }
	}
}
