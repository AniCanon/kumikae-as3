function neighbours(cell:int):Sequence.<int> {
	yield cell - 1;
	function yield(value:int):int { return value; }
	var consume:Function = function (yield:Function):void { yield(cell); };
	if (cell > 0) yield -cell;
	yield: while (cell > 0) { yield (cell--); break yield; }
	yield yield(cell + 1);
}
function useYield(yield:Function, obj:Object):void {
	yield(1);
	yield = obj.yield;
}
function forward(cell:int):Sequence.<int> {
	function inner():Sequence.<int> { yield cell; }
	return inner();
}
