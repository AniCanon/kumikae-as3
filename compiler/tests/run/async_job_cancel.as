package {
	import kumikae.concurrent.AtomicInt;
	public class async_job_cancel {
		public function async_job_cancel() { run(); }
		private static function spin(entered:AtomicInt):int {
			entered.store(1);
			while (true) {}
			return 0;
		}
		private static function after():int { return 17; }
		private async function run():void {
			trace("capacity", Task.workers > 0 && Task.workers <= 4);
			var entered:AtomicInt = new AtomicInt();
			var job:Task.<int> = Task.run(spin, entered);
			while (entered.load() == 0) await Task.delay(0);
			job.cancel();
			try { await job; } catch (error:Cancelled) { trace("cancelled"); }
			trace("next", await Task.run(after));
		}
	}
}
