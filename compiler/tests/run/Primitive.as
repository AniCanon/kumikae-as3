package {
    public class Primitive {
        public function Primitive() { consume(); }
        private async function values():Stream.<int> {
            yield 1;
            throw "failed during yield";
        }
        private async function consume():void {
            for each await (var value:int in values()) trace(value);
        }
    }
}
