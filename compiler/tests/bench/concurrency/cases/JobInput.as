package {
	public class JobInput extends AsCase {
		public static function sumEndpoints(data:Vector.<Number>):Number {
			return data.length + data[0] + data[data.length - 1];
		}
		private static function submit():Task.<Number> {
			var data:Vector.<Number> = new Vector.<Number>(1000000);
			data[0] = 2;
			data[data.length - 1] = 7;
			return Task.run(sumEndpoints, data);
		}
		override protected async function measure():Number { return await submit(); }
	}
}
