package {
	public class primitive_equality {
		public function primitive_equality() {
			trace(5 == null, "2" == 2, 2 !== true);
			compare(0, false, "0");
			compare(1, true, "2");
		}

		private function compare(n:Number, b:Boolean, s:String):void {
			trace(n == null, null !== n, null == b, b !== null);
			trace(s == n, n != s, s === n, n !== s);
			trace(s == b, b != s, b === s, s !== b);
			trace(b == n, n === b, b !== n);
		}
	}
}
