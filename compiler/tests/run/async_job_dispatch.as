package {
	public class async_job_dispatch {
		public static var gameOnly:int = 99;
		public function async_job_dispatch() { run(); }

		private static function add(a:int, b:int):int { return a + b; }
		private static function fill(v:Vector.<int>):Vector.<int> {
			for (var i:int = 0; i < v.length; ++i) v[i] = add(v[i], Constants.STEP);
			return v;
		}
		private static function capture(seed:int):int {
			var local:Function = function(n:int):int { return seed + n; };
			return int(local(7));
		}
		private static function readDynamic(name:String):int {
			var type:* = async_job_dispatch;
			return int(type[name]);
		}
		private async function run():void {
			var input:Vector.<int> = new <int>[0, 10, 20];
			var result:Vector.<int> = await Task.run(fill, input);
			trace("vector", result[0], result[2], input[2]);
			trace("callback", await Task.run(capture, 11));
			try { await Task.run(readDynamic, "gameOnly"); }
			catch (e:Error) { trace("private static", e.message.indexOf("plain static constants") >= 0); }
		}
	}
}

class Constants { public static const STEP:int = 5; }
