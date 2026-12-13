package {
	public class offset_compare {
		private function compare(x:int, y:int):void {
			trace(x + 7 < y + 6, x - 13 <= y - 14, x + 19 == y + 19,
				x + 11 > y + 17, x - 5 >= y + 3, 23 + x - 9 != y + 14, x + 4294967295 <= y, x + 4294967295 < y,
				x - 4294967295 <= y, x + 4 == y - 1);
		}
		private function unsignedCompare(x:uint, y:uint):void {
			trace(x + 5 <= y + 4, x + 9 == y + 9, x - 3 < y + 8, x + 4294967295 <= y, x - 4294967295 > y, x + 6 < int(y));
		}
		private function numeric(x:Number, y:int):Boolean { return x + 3 < y + 7; }
		private function remembered(x:int, y:int):Boolean {
			var previous:Number = x + 5;
			x = y;
			return previous == x + 3;
		}
		private function wrapped(x:int, y:int):Boolean { return int(x + 5) < y; }
		public function offset_compare() {
			trace(numeric(NaN, 0), numeric(Infinity, 1), numeric(3.75, 0));
			trace(remembered(0, 2), remembered(2, 2), wrapped(int.MAX_VALUE, 0));
			var values:Vector.<int> = new <int>[int.MIN_VALUE, -10, -1, 0, 1, 7, int.MAX_VALUE];
			for each (var x:int in values) for each (var y:int in values) {
				compare(x, y);
				unsignedCompare(uint(x), uint(y));
			}
		}
	}
}
