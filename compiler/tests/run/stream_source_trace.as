package {
    public class stream_source_trace {
        private async function values():Stream.<int> {
            yield 1;
            throw new Error("after yield");
        }
        private async function read():void {
            try {
                for each await (var value:int in values()) trace(value);
            } catch (error:Error) {
                var stack:String = error.getStackTrace();
                trace(stack.indexOf("stream_source_trace.as:5") >= 0,
                    stack.split("at stream_source_trace/values()").length - 1,
                    stack.split("awaited at stream_source_trace/read()").length - 1);
            }
        }
        public function stream_source_trace() { read(); }
    }
}
