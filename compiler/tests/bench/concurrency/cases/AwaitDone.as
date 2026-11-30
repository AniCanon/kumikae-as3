package {
	public class AwaitDone extends AsCase {
		private async function done(n:int):int { return n; }
		override protected async function measure():Number {
			var sum:int = 0;
			for (var i:int = 0; i < 20000; ++i) sum += await done(i);
			return sum;
		}
	}
}
