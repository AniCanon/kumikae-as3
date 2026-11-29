package {
	public class Jobs extends AsCase {
		public static function work(n:int):int { return n + 1; }
		override protected async function measure():Number {
			var jobs:Vector.<Task.<int>> = new Vector.<Task.<int>>(1000);
			for (var i:int = 0; i < 1000; ++i) jobs[i] = Task.run(work, i);
			var values:Vector.<int> = await Task.all(jobs);
			var sum:int = 0;
			for each (var n:int in values) sum += n;
			return sum;
		}
	}
}
