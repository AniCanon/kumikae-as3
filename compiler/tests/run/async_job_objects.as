package {
	public class async_job_objects {
		private static function copy(value:Array):Array {
			var item:Object = value[1];
			item.count += 1;
			return value;
		}
		private async function check():void {
			var item:Object = {count: 2};
			var input:Array = [null, item, item];
			input.push(input);
			input["extra"] = item;
			var output:Array = await Task.run(copy, input);
			trace(output !== input, output[1] === output[2], output[3] === output, output["extra"] === output[1]);
			trace(item.count, output[1].count, output[0] === null);
			var fields:UserFields = new UserFields();
			fields.$current = 9;
			var owned:Array = await Task.run(copy, [fields, item]);
			trace((owned[0] as UserFields).$current);
			try { await Task.run(copy, [Task.delay(0), item]); }
			catch (error:Error) { trace("task refused"); }
		}
		public function async_job_objects() { check(); }
	}
}

class UserFields { public var $current:int; }
