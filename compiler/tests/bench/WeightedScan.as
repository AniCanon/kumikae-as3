package {
	// Propagate the cheapest cost from the left, paying seven per cell.
	public class WeightedScan {
		public function WeightedScan() {
			var costs:Vector.<int> = new Vector.<int>(4096);
			for (var i:int = 0; i < costs.length; i++) costs[i] = (i * 997) & 65535;
			var sum:uint = 0;
			for (var pass:int = 0; pass < 12000; pass++) {
				var best:int = pass;
				for (i = 0; i < costs.length; i++) {
					var candidate:int = costs[i];
					if (best + 7 < candidate) candidate = best + 7;
					best = candidate;
					sum += best;
				}
			}
			trace(sum);
		}
	}
}
