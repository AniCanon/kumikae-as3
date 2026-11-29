package {
	public class async_pending {
		private async function work(first:int = 2):int {
			var local:String = "kept";
			trace("child entered");
			await Task.delay(0);
			trace(local, first);
			return first + 1;
		}
		private async function follow():void {
			try {
				var result:int = 10 + await work();
				trace("result", result);
			} finally { trace("parent finally"); }
		}
		public function async_pending() {
			follow();
			trace("constructor ends");
		}
	}
}
