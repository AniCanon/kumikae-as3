package {
    public class sequence_iteration {
        public function sequence_iteration() {
            var pending:Sequence.<int> = numbers(1);
            trace("created");
            for each (var n:int in pending) {
                trace("item", n);
                if (n == 2) break;
            }
            for each (var ended:int in pending) trace("unexpected", ended);
            trace("early", first(numbers(5)));
            try {
                for each (var value:int in numbers(7)) throw new Error("consumer");
            } catch (e:Error) { trace(e.message); }
            outer: for each (var a:int in numbers(8)) {
                for each (var b:int in numbers(12)) {
                    trace("nested", a, b);
                    continue outer;
                }
            }
            var absent:Sequence.<int>;
            for each (var unused:int in absent) trace("unexpected null", unused);
            var f:Function = function():Sequence.<String> { yield "local"; };
            var words:Sequence.<String> = f();
            for each (var word:String in words) trace(word);
        }
        private function numbers(start:int):Sequence.<int> {
            trace("start", start);
            try {
                for (var i:int = 0; i < 3; i++) yield start + i;
            } finally { trace("close", start); }
        }
        private function first(values:Sequence.<int>):int {
            for each (var n:int in values) return n;
            return -1;
        }
    }
}
