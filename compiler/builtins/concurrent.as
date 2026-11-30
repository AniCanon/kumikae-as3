package kumikae.concurrent {
	/** Thrown at a waiting await when its task is cancelled. */
	public final class Cancelled {
		/** Returns the stack at the point where the cancellation is inspected. */
		public native function getStackTrace():String;
	}

	/** A persistent worker with a private handler instance. Written Worker.<Input,Output>. */
	public final native class Worker {
		/** Constructs a private handler implementing onMessage(input):output. Replies call onReply(id, output); failures call onFailure(id, trace) on the owner. */
		public native function Worker(handler:Class, onReply:Function, onFailure:Function);
		/** Copies one message to the worker and returns its request ID. */
		public native function post(message:*):uint;
		/** Delivers completed replies and failures on this thread. */
		public native function drain():void;
		/** Stops accepting messages and allows queued work to finish. */
		public native function close():void;
	}
}
