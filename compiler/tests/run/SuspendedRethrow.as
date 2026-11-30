package {
	public class SuspendedRethrow {
		public function SuspendedRethrow() { work(); }
		private function fail():void {
			throw "unobserved after finally";
		}
		private async function work():void {
			try {
				fail();
			} finally {
				await Task.delay(0);
				trace("cleanup");
			}
		}
	}
}
