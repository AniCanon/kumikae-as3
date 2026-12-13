package {
	public class successor_compare {
		private function before(x:int, y:int):Boolean { return x + 1 < y; }
		private function unsignedBefore(x:uint, y:int):Boolean { return x + 1 < y; }
		private function otherStep(x:int, y:int):Boolean { return x + 2 < y; }
		public function successor_compare() {
			trace(before(int.MIN_VALUE, int.MIN_VALUE + 1), before(int.MIN_VALUE, int.MAX_VALUE));
			trace(before(int.MAX_VALUE, int.MIN_VALUE), before(int.MAX_VALUE, int.MAX_VALUE));
			trace(before(int.MAX_VALUE - 2, int.MAX_VALUE), before(int.MAX_VALUE - 1, int.MAX_VALUE));
			trace(unsignedBefore(uint.MAX_VALUE, 2), otherStep(0, 2), otherStep(0, 3));
			trace(before(-2, 0), before(-1, 0), before(0, 0), before(1, 0));
		}
	}
}
