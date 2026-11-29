package {
	public class sequence_factory {
		private var opened:int = 0;
		private function numbers(first:int = 3):Sequence.<int> {
			opened++;
			yield first;
		}
		public function sequence_factory() {
			var stream:Sequence.<int> = numbers();
			trace(opened, stream != null);
		}
	}
}
