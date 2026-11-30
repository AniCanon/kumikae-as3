package {
    import godot.Node;
    import kumikae.concurrent.Worker;

    public class DebugMail extends Node {
        public var background:int;
        public var replies:int;
        public var last:int;
        public var jobResult:int;
        private var worker:Worker.<int,int>;

        public function start():void {
            worker = new Worker.<int,int>(Calculator, reply, failed);
            worker.post(7);
            worker.post(3);
            worker.close();
            other();
        }
        private function reply(id:uint, value:int):void {
            replies++;
            if (id == 1 && value != 22) { trace("wrong first reply", value); return; }
            last = value;
            if (id == 2) pooled();
        }
        private function failed(id:uint, message:String):void { trace("failed request", id, message); }
        private async function other():void { background = await Task.run(multiply, 5); }
        private static function multiply(value:int):int { return value * 5; }
        private async function pooled():void { jobResult = await Task.run(add, 8); }
        private static function add(value:int):int {
            var subtotal:int = value + 30;
            return subtotal + 4;
        }
    }
}
interface Handler { function onMessage(value:int):int; }
class Calculator implements Handler {
    private var calls:int;
    public function onMessage(value:int):int {
        var saved:int = value * 3;
        saved = bump(saved);
        return saved;
    }
    private function bump(value:int):int {
        calls += 1;
        return value + calls;
    }
}

