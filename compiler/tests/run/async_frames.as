package {
	public class async_frames {
		private async function twice(n:int):int { trace("twice", n); return n * 2; }
		private async function failed():int { throw new Error("failed child"); }
		private async function chain(start:int):void {
			var keep:int = start + 1;
			try {
				trace("value", keep + await twice(start));
				await failed();
			} catch (e:Error) { trace("caught", e.message); }
			finally { trace("finally", keep); }
		}
		public function async_frames() {
			trace("before");
			chain(3);
			trace("after");
		}
	}
}
