package kumikae.concurrent {
	/** A shared signed 32-bit integer. Read-modify-write operations return the previous value. */
	public final native class AtomicInt {
		public native function AtomicInt(value:int = 0);
		public native function load():int;
		public native function store(value:int):void;
		public native function add(delta:int):int;
		public native function compareExchange(expected:int, replacement:int):int;
	}
}
