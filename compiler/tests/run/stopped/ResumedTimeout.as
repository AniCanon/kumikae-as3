package {
	public class ResumedTimeout {
		public function ResumedTimeout() { drive(); }
		private async function work(spin:Boolean):int {
			await Task.delay(0);
			while (spin) {}
			return 11;
		}
		private async function drive():void {
			try { await work(true); }
			catch (e:Error) { trace("timeout", e.message.indexOf("1502") >= 0); }
			trace("fresh", await work(false));
		}
	}
}
