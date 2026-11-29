package {
	public class sequence_suspension {
		private function defaults(n:int = 7):Sequence.<int> {
			yield arguments.length;
			yield n;
		}
		private function nested(start:int):Sequence.<int> {
			function bump():int { return ++start; }
			for each (var n:int in defaults(bump())) {
				yield n;
				yield bump();
			}
		}
		private function unwind():Sequence.<String> {
			try {
				try {
					yield "before";
					throw new Error("boom");
				} catch (e:Error) {
					yield e.message;
					throw e;
				} finally {
					trace("inner cleanup");
				}
			} finally {
				trace("outer cleanup");
			}
		}
		private function cleanupYields():Sequence.<String> {
			try { yield "body"; }
			finally {
				trace("cleanup enters");
				yield "cleanup";
				trace("cleanup ends");
			}
		}
		public function sequence_suspension() {
			for each (var missing:int in defaults()) trace("default", missing);
			for each (var provided:int in defaults(7)) trace("explicit", provided);
			for each (var item:int in nested(10)) trace("closure", item);
			try {
				for each (var text:String in unwind()) trace("unwind", text);
			} catch (e:Error) { trace("caught", e.message); }
			for each (var early:String in cleanupYields()) { trace("early", early); break; }
			for each (var normal:String in cleanupYields()) trace("normal", normal);
		}
	}
}
