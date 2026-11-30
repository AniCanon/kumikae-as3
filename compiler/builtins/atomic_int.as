package kumikae.concurrent {
	/** A shared signed 32-bit integer. Read-modify-write operations return the previous value. */
	public final native class AtomicInt {
		/** Creates a shared counter with the given initial value. */
		public native function AtomicInt(value:int = 0);
		/** Reads the current value. */
		public native function load():int;
		/** Replaces the current value. */
		public native function store(value:int):void;
		/** Adds delta atomically and returns the previous value. */
		public native function add(delta:int):int;
		/** Replaces the value if it equals expected, and returns the previous value. */
		public native function compareExchange(expected:int, replacement:int):int;
	}
}
