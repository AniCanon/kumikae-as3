package {
	public class PendingAwaits extends AsCase {
		private async function wait():void { await pulse; }
		override public function setup():void {
			for (var i:int = 0; i < 50000; ++i) wait();
		}
	}
}
