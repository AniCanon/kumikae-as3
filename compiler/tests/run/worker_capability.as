package {
	public class worker_capability {
		public function worker_capability() {
			trace(Task.supportsWorkerType("int"), Task.supportsWorkerType("String"));
			trace(Task.supportsWorkerType("Node"), Task.supportsWorkerType("Image"), Task.supportsWorkerType("no-such-type"));
		}
	}
}
