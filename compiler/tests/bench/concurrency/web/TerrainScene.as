package {
	import godot.Node;
	import kumikae.concurrent.Worker;

	public class TerrainScene extends Node {
		private var thread:Worker.<TerrainRequest,Vector.<byte>>;
		private var local:Terrain = new Terrain();
		private var bytes:Vector.<byte>;
		public var resultReady:Boolean;
		public var errorMessage:String;

		public function start():void {
			thread = new Worker.<TerrainRequest,Vector.<byte>>(Terrain, reply, failed);
		}

		public function submit(seed:uint, worker:Boolean, side:int = 1024):void {
			resultReady = false;
			var message:TerrainRequest = new TerrainRequest(seed, side);
			if (worker) {
				thread.post(message);
			} else {
				bytes = local.onMessage(message);
				resultReady = true;
			}
		}

		private function reply(id:uint, result:Vector.<byte>):void {
			bytes = result;
			resultReady = true;
		}

		private function failed(id:uint, error:String):void {
			errorMessage = error;
			resultReady = true;
		}

		public function checksum():uint {
			var a:uint = 1, b:uint = 0;
			for (var i:int = 0; i < bytes.length; ++i) {
				a = (a + bytes[i]) % 65521;
				b = (b + a) % 65521;
			}
			return (b << 16) | a;
		}

		public function finish():void { thread.close(); }
	}
}

interface ITerrainHandler {
	function onMessage(request:TerrainRequest):Vector.<byte>;
}

final class Terrain implements ITerrainHandler {
	public function onMessage(request:TerrainRequest):Vector.<byte> {
		var side:int = request.side;
		var pixels:Vector.<byte> = new Vector.<byte>(side * side);
		var state:uint = request.seed;
		for (var y:int = 0; y < side; ++y) {
			for (var x:int = 0; x < side; ++x) {
				state ^= state << 13;
				state ^= state >>> 17;
				state ^= state << 5;
				var ridge:int = (x ^ y) & 63;
				pixels[y * side + x] = byte(2 * ridge + (state & 127));
			}
		}
		return pixels;
	}
}

final class TerrainRequest {
	public var seed:uint;
	public var side:int;

	public function TerrainRequest(seed:uint, side:int) {
		this.seed = seed;
		this.side = side;
	}
}
