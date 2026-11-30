package {
	public class async_jobs {
		public function async_jobs() {
			follow();
			trace("constructor ends");
		}

		private static function sum(a:int, b:int = 2):int { return a + b; }
		private static function fail():int { throw new Error("bad terrain"); }

		private async function follow():void {
			var task:Task.<int> = Task.run(sum, 40);
			trace("sum", await task);
			try {
				await Task.run(fail);
			} catch (error:Error) {
				trace("failed", error.getStackTrace().indexOf("async_jobs/fail") >= 0);
			}
			trace("next", await Task.run(sum, 1, 4));
		}
	}
}
