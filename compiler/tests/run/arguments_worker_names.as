package {
	public class arguments_worker_names {
		public function arguments_worker_names() { check(1); }
		private function check(x:int):void {
			try { arguments.each(1); } catch (e:TypeError) { trace(e.errorID); }
			try { arguments.eachAsync(1); } catch (e:TypeError) { trace(e.errorID); }
		}
	}
}
