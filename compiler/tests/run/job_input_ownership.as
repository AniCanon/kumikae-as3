package {
	public class job_input_ownership {
		private static var kept:Vector.<Number>;

		public function job_input_ownership() { verify(); }

		private static function edit(data:Vector.<Number>):Number {
			var first:Number = data[0];
			data[0] = 91;
			return first + data.length;
		}

		private static function submit():Task.<Number> {
			var data:Vector.<Number> = new Vector.<Number>(8192, true);
			data[0] = 5;
			return Task.run(edit, data);
		}

		private static function sendAliased():Task.<Number> {
			var data:Vector.<Number> = new Vector.<Number>(8192);
			data[0] = 7;
			kept = data;
			return Task.run(edit, data);
		}

		private async function verify():void {
			trace("last use", await submit());
			var task:Task.<Number> = sendAliased();
			kept[0] = 41;
			trace("alias", await task, kept[0], kept.length);
			var data:Vector.<Number> = new Vector.<Number>(8192);
			data[0] = 11;
			var reusable:Task.<Number> = Task.run(edit, data);
			data[0] = 17;
			trace("reuse", await reusable, data[0], data.length);
		}
	}
}
