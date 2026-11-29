package {
	public class async_start_trace {
		public function async_start_trace() { run(); }
		private function boom():void { throw new Error("boom"); }
		private async function recurse(n:int):int {
			if (n == 0) return 0;
			if (n == 1) {
				var timer:Task = Task.delay(0);
				boom();
				await timer;
				return 1;
			}
			if (n == 4) return 1 + await recurse(n - 1);
			return 1 + await recurse(n - 1);
		}
		private static function lines(e:Error):String {
			var found:Array = [];
			for each (var line:String in e.getStackTrace().split("\n")) {
				if (line.indexOf("\tat async_start_trace/recurse()") == 0)
					found.push(line.substring(line.lastIndexOf(":") + 1, line.length - 1));
			}
			return found.join(",");
		}
		private async function run():void {
			try { await recurse(4); } catch (e:Error) { trace("direct", lines(e)); }
			var task:Task.<int> = recurse(4);
			try { await task; } catch (f:Error) { trace("exposed", lines(f)); }
		}
	}
}
