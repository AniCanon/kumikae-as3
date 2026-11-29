package {
    public class async_delay {
        public function async_delay() {
            collect();
            trace("started");
        }

        private async function answer():int {
            await Task.delay(0);
            return 42;
        }

        private async function collect():void {
            trace("before");
            try {
                trace("answer", await answer());
            } finally {
                trace("cleanup");
            }
        }
    }
}
