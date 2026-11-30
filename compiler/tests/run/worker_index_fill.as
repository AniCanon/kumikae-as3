package {
	public class worker_index_fill {
		public function worker_index_fill() { run(); }

		private static function make(n:int):Vector.<Number> {
			var data:Vector.<Number> = new Vector.<Number>(n);
			for (var i:int=3; i<data.length; ++i) data[i]=i;
			return data;
		}

		private static function variants(n:int):Boolean {
			var bytes:Vector.<byte> = new Vector.<byte>(n);
			var floats:Vector.<float> = new Vector.<float>(n);
			var ints:Vector.<int> = new Vector.<int>(n);
			var unsigned:Vector.<uint> = new Vector.<uint>(n);
			for (var b:int=0; b<bytes.length; ++b) bytes[b]=byte(b);
			for (var f:int=0; f<floats.length; ++f) floats[f]=f;
			for (var i:int=0; i<ints.length; ++i) ints[i]=-7;
			for (var u:int=0; u<unsigned.length; ++u) unsigned[u]=u;
			for (var k:int=0;k<n;++k) {
				if (bytes[k] != (k & 255) || floats[k] != k || ints[k] != -7 || unsigned[k] != k) return false;
			}
			return true;
		}

		private async function run():void {
			var data:Vector.<Number> = await Task.run(make, 10003);
			var good:Boolean = true;
			for (var i:int=0; i<data.length; ++i) if (data[i] != (i < 3 ? 0 : i)) good = false;
			trace(good, await Task.run(variants, 8195), data.length);
		}
	}
}
