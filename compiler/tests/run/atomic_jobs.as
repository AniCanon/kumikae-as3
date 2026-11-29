package {
	import kumikae.concurrent.AtomicInt;

	public class atomic_jobs {
		public function atomic_jobs() { run(); }
		private static function change(cell:AtomicInt):AtomicInt {
			cell.add(5);
			return cell;
		}
		private async function run():void {
			var original:AtomicInt = new AtomicInt(2);
			var other:AtomicInt = await Task.run(change, original);
			trace(original.load(), other.add(4), original.load());
		}
	}
}
