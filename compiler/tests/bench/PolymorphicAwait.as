package {
	public class PolymorphicAwait {
		public function PolymorphicAwait() { measure(new Plain(), new Sometimes()); }

		private async function measure(a:Plain, b:Plain):void {
			var checksum:int;
			for (var i:int = 0; i < 200000; i++) {
				var concrete:Plain = (i & 1) == 0 ? a : b;
				var contract:Mix = concrete;
				var pause:Boolean = (i & 4095) == 1;
				checksum += await concrete.mix(i & 255, pause);
				checksum += await contract.mix(i & 255, pause);
			}
			trace(checksum);
		}
	}
}
interface Mix { async function mix(x:int, pause:Boolean):int; }
class Plain implements Mix {
	public async function mix(x:int, pause:Boolean):int { return x + 1; }
}
class Sometimes extends Plain {
	override public async function mix(x:int, pause:Boolean):int {
		if (pause) await Task.delay(0);
		return x + 2;
	}
}
