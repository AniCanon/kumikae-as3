package {
	import kumikae.concurrent.AtomicInt;
	import kumikae.concurrent.Parallel;
	public class parallel_each {
		public function parallel_each() {
			var data:Vector.<int> = new Vector.<int>(4096);
			var count:AtomicInt = new AtomicInt();
			var base:int = 17;
			Parallel.each(data.length, function(i:int):void {
				data[i] = (i * 7 + base) ^ i;
				count.add(1);
			});
			Parallel.each(data.length, function(i:int):void { data[i] += 2; });
			var correct:Boolean = true;
			for (var i:int = 0; i < data.length; ++i) {
				if (data[i] != (((i * 7 + base) ^ i) + 2)) correct = false;
			}
			trace(correct, count.load(), data[0], data[4095]);
			Parallel.each(0, function(i:int):void { count.add(1); });
			trace(count.load());
		}
	}
}
