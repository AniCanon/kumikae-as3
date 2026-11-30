package kumikae.concurrent {
	/** Indexed loops over independent elements of pre-sized numeric vectors. */
	public final native class Parallel {
		/** Runs the indexed body for every index from zero up to count and waits for completion. */
		public static native function each(count:int, body:Function):void;
		/** Computes indexed numeric updates from snapshots and commits them together on completion. */
		public static native function eachAsync(count:int, body:Function):Task;
	}
}
