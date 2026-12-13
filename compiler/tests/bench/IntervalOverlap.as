package {
	// Count overlapping horizontal spans after moving the second set five units.
	public class IntervalOverlap {
		public function IntervalOverlap() {
			var positions:Vector.<int> = new Vector.<int>(4096);
			for (var i:int = 0; i < positions.length; i++) positions[i] = ((i * 977) & 1023) - 512;
			var hits:int = 0;
			for (var pass:int = 0; pass < 12000; pass++) {
				var x:int = (pass & 1023) - 512;
				for (i = 0; i < positions.length; i++) {
					var y:int = positions[i];
					if (x + 48 >= y + 5 && y + 37 >= x) hits++;
				}
			}
			trace(hits);
		}
	}
}
