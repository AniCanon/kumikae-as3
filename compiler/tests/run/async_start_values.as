package {
	public class async_start_values {
		private var saved:Task.<*>;
		private var calls:int;
		public function async_start_values() { run(); }
		private async function dynamicResult(value:*):* { return value; }
		private async function option(pause:Boolean, first:int = 3, second:int = 4):int {
			var original:int = arguments.length;
			if (pause) await Task.delay(0);
			return original * 100 + first * 10 + second;
		}
		private async function rest(pause:Boolean, ...items):int {
			if (pause) await Task.delay(0);
			return items.length * 100 + int(items[0]);
		}
		private async function recursive(n:int):int {
			if (n < 1) return 9;
			var next:Task.<int> = arguments.callee(n - 1);
			return 1 + await next;
		}
		private async function checked(n:int):int {
			try {
				if (n < 0) throw new Error("negative");
				return n + 1;
			} catch (e:Error) {
				return e.message.length;
			} finally {
				++calls;
			}
		}
		private async function run():void {
			saved = dynamicResult(23);
			trace(await dynamicResult(saved) === saved, await saved);
			trace(await dynamicResult(undefined) === undefined, await dynamicResult(null) === null);
			trace(await option(false), await option(true), await option(true, 7), await option(false, 1, 2));
			trace(await rest(false, 4, 5), await rest(true, 7, 8, 9), await recursive(3));
			var a:Task.<int> = checked(-1);
			var b:Task.<int> = checked(8);
			trace(a !== b, await a, await b, await checked(-1), calls);
		}
	}
}
