package {
	import kumikae.concurrent.AtomicInt;
	public class atomic_int {
		public function atomic_int() {
			var cell:AtomicInt = new AtomicInt(7);
			trace(cell.load(), cell.add(3), cell.compareExchange(10, -4), cell.compareExchange(10, 20), cell.load());
			cell.store(2147483647);
			trace(cell.add(1), cell.load(), new AtomicInt().load());
		}
	}
}
