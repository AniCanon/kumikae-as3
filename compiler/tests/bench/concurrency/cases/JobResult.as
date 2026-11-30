package {
	public class JobResult extends AsCase {
		public static function make():Vector.<Number> {
			var data:Vector.<Number> = new Vector.<Number>(1000000);
			for (var i:int = 0; i < data.length; ++i) data[i] = i;
			return data;
		}
		override protected async function measure():Number {
			var data:Vector.<Number> = await Task.run(make);
			return data.length + data[0] + data[999999];
		}
	}
}
