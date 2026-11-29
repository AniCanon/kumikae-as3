package {
	public class Generator extends AsCase {
		private function numbers():Sequence.<int> {
			for (var i:int = 0; i < 20000; ++i) yield i;
		}
		override protected async function measure():Number {
			var sum:int = 0;
			for each (var n:int in numbers()) sum += n;
			return sum;
		}
	}
}
