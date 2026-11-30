package {
	public class AwaitChain extends AsCase {
		private async function chain(depth:int):int {
			if (depth == 1) { await Task.delay(0); return 1; }
			return 1 + await chain(depth - 1);
		}
		override protected async function measure():Number {
			var jobs:Vector.<Task.<int>> = new Vector.<Task.<int>>(1000);
			for (var i:int = 0; i < jobs.length; ++i) jobs[i] = chain(8);
			var sum:int = 0;
			var values:Vector.<int> = await Task.all(jobs);
			for each (var n:int in values) sum += n;
			return sum;
		}
	}
}
