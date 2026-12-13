package {
	// Count jobs that can finish before an unsigned timer deadline.
	public class DeadlineScan {
		public function DeadlineScan() {
			var starts:Vector.<uint> = new Vector.<uint>(4096);
			for (var i:int = 0; i < starts.length; i++) starts[i] = uint.MAX_VALUE - ((i * 997) & 65535);
			var ready:int = 0;
			for (var pass:int = 0; pass < 12000; pass++) {
				var deadline:uint = uint.MAX_VALUE - (pass & 65535);
				for (i = 0; i < starts.length; i++) {
					if (starts[i] + 64 <= deadline) ready++;
				}
			}
			trace(ready);
		}
	}
}
