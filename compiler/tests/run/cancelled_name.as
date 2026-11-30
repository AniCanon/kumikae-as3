package {
	public class cancelled_name {
		public function cancelled_name() {
			trace(new Cancelled().value);
			var task:Task = waiting();
			task.cancel();
		}
		private async function waiting():void {
			try { await Task.delay(10); }
			catch (user:Cancelled) { trace("wrong cancellation"); }
			catch (token:kumikae.concurrent.Cancelled) { trace("cancelled", token.getStackTrace() != null); }
		}
	}
}
