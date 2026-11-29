package {
	public class async_chain_errors {
		private var owner:Task;
		private var failure:Error;
		public function async_chain_errors() { owner = exercise(); }
		private async function chain(depth:int, fail:Boolean):int {
			if (depth == 0) {
				await Task.delay(0);
				if (fail) { failure = new Error("root cause"); throw failure; }
				return 1;
			}
			return 1 + await chain(depth - 1, fail);
		}
		private async function stopAndFail():int { owner.cancel(); throw failure; }
		private async function exercise():void {
			try { await chain(3, true); }
			catch (e:Error) {
				var stack:String = e.getStackTrace();
				trace(e === failure, stack.split("awaited at async_chain_errors/chain()").length - 1,
					stack.split("awaited at async_chain_errors/exercise()").length - 1,
					stack.indexOf("async_chain_errors.as:9]") >= 0, stack.indexOf("async_chain_errors.as:12]") >= 0);
			}
			trace("recovered", await chain(3, false));
			var retry:Task.<int> = stopAndFail();
			try { await retry; } catch (c:Cancelled) { trace("cancelled first"); }
			try { await retry; } catch (second:Error) { trace("retained failure", second === failure); }
		}
	}
}
