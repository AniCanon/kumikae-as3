package {
    public class async_cancel {
        private async function untilCancelled(token:Task):int {
            try {
                await token;
                return 0;
            } catch (error:Error) {
                trace("unexpected Error");
            } finally { trace("cancel cleanup"); }
            return -1;
        }
        private async function observe(child:Task.<int>):void {
            try { await child; } catch (stopped:Cancelled) { trace("cancel observed"); }
        }
        public function async_cancel() {
            var timer:Task = Task.delay(0);
            var child:Task.<int> = untilCancelled(timer);
            observe(child);
            child.cancel();
            child.cancel();
            trace("requested");
        }
    }
}
