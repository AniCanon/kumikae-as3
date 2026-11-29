package {
	public class StreamItems extends AsCase {
		private async function numbers():Stream.<int> {
			for (var i:int = 0; i < 20000; ++i) yield i;
		}
		override protected async function measure():Number {
			var sum:int = 0;
			for each await (var n:int in numbers()) sum += n;
			return sum;
		}
	}
}
