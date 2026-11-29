package {
    public class async_groups {
        private async function nextValue(value:int):int {
            await Task.delay(0);
            return value;
        }
        private async function bad():int {
            await Task.delay(0);
            throw new Error("bad input");
        }
        private async function collect():void {
            var first:Task.<int> = nextValue(10);
            var second:Task.<int> = nextValue(20);
            var group:Vector.<Task.<int>> = new <Task.<int>>[second, first, second];
            var winner:Task.<int> = Task.any(group);
            var answers:Vector.<int> = await Task.all(group);
            trace("values", answers.join(","), "first", await winner);
            try {
                await Task.all(new <Task.<int>>[bad(), nextValue(30)]);
            } catch (e:Error) { trace("group", e.message); }
        }
        public function async_groups() { collect(); }
    }
}
