package kumikae.concurrent {
	public final native class Parallel {
		/** Runs the indexed body for every index from zero up to count and waits for completion. */
		public static native function each(count:int, body:Function):void;
	}
}
