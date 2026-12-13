package {
	public class offset_loop {
		private function copy(a:Vector.<int>, b:Vector.<int>, base:int, end:int):void {
			for (var i:int = 1; i <= end; i++) a[i] = b[int(base + i - 1)];
		}
		public function offset_loop() {
			var a:Vector.<int> = new Vector.<int>(4);
			var b:Vector.<int> = new Vector.<int>(3);
			b[1] = 7;
			b[2] = 9;
			copy(a, b, 0, 3);
			trace(a.join(","));
			copy(a, b, -1, 0);
			try { copy(a, b, 2147483647, 2); } catch (overflow:RangeError) { trace(overflow.errorID); }
			try { copy(a, b, 1, 3); } catch (e:RangeError) { trace(e.errorID); }
			trace(a.join(","));
		}
	}
}
