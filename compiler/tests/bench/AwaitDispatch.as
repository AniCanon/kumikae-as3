package {
	public class AwaitDispatch {
		public function AwaitDispatch() { measure(new Inherited(), new Implementation()); }

		private async function measure(concrete:Work, contract:WorkContract):void {
			var checksum:int = 0;
			for (var i:int = 0; i < 200000; ++i) {
				checksum += await concrete.step(i & 255);
				checksum += await contract.job(i & 255, (i & 2047) == 0);
			}
			trace(checksum);
		}
	}
}
class Work {
	public async function step(x:int):int { return x + 1; }
}
class Inherited extends Work {}
interface WorkContract {
	async function job(x:int, pause:Boolean):int;
}
class Implementation implements WorkContract {
	public async function job(x:int, pause:Boolean):int {
		if (pause) await Task.delay(0);
		return x + 2;
	}
}
