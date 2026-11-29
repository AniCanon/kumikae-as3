# The AS3 standard library

The top-level AS3 types and functions are available in every script. Select a name in completion to see
its declaration, parameter types, and description. You can browse those same descriptions together in the
[top-level library](../compiler/builtins/toplevel.as) and [flash.utils](../compiler/builtins/flash_utils.as).

## Choose a collection

| Type | Use it for | Example |
|---|---|---|
| `Vector.<T>` | An indexed sequence with one declared element type | `var scores:Vector.<int> = new <int>[8, 13];` |
| `Array` | An indexed sequence that can mix types | `var row:Array = ["Ada", 13];` |
| `Object` | A record whose properties have string names | `var save:Object = {level: 2, coins: 13};` |
| `flash.utils.Dictionary` | A lookup table where each object can be a distinct key | `var visits:Dictionary = new Dictionary();` after `import flash.utils.Dictionary;` |

Both arrays and vectors support `push`, `pop`, `slice`, and `splice`. Use `slice` to copy a range.
Use `splice` to edit the collection and retrieve the elements you removed.

```actionscript
var scores:Vector.<int> = new <int>[8, 13];
trace(scores.push(21));       // 3, the new length
trace(scores.slice(1, 3));    // 13,21
trace(scores.splice(1, 1));   // 13
trace(scores.join(", "));     // 8, 21
```

## Numbers and text

Use `int` for signed 32-bit counts, `uint` for unsigned 32-bit values, and `Number` for fractions and
trigonometry. `Int64` holds signed 64-bit values returned by Godot, including integer IDs that a
`Number` would round. `Math.sin`, `Math.cos`, and the angles returned by `Math.atan2` use radians.

String indices and lengths are measured in UTF-16 code units. An unsuccessful `indexOf` returns
`-1`. A failed numeric parse returns `NaN`, which you can test with `isNaN`.

```actionscript
trace("🎮".length);                  // 2
trace("level_12".substring(6));      // 12
trace(parseInt("ff", 16));           // 255
trace(isNaN(parseFloat("locked")));  // true
```

## JSON, dates, and errors

Use `JSON.stringify` to serialize an AS3 record and `JSON.parse` to read it. A malformed input raises
`SyntaxError`. Use `Date.time` when a save file needs a numeric timestamp in milliseconds since the Unix epoch.

```actionscript
var save:Object = {level: 2, coins: 13};
var loaded:Object = JSON.parse(JSON.stringify(save));
trace(loaded.level, loaded.coins);   // 2 13

try {
    JSON.parse("[1,]");
} catch (error:SyntaxError) {
    trace(error.name);               // SyntaxError
}
```

The [language guide](language.md#values-and-collections) describes collection order, string conversions,
regular expressions, and differences from Flash. Godot also has engine-side types such as `GodotArray`
and `GodotDictionary`. Their declarations and calling conventions are in [Using AS3 in Godot](godot.md#how-godots-api-is-named).

## Concurrency

`Task` is a top-level type. Import `Worker`, `Parallel` and `AtomicInt` from
`kumikae.concurrent`. Godot types such as `Image` and `Color` stay in `godot`.

### Keep a worker alive

A `Worker.<Input,Output>` creates one instance of your handler in its own interpreter. Declare an
interface with a public `onMessage(value:Input):Output` method and implement it in a class that
can be constructed without arguments. The runtime calls that method once for each message, in order.

```actionscript
package {
    import kumikae.concurrent.Worker;

    public class ScoreCounter {
        private var worker:Worker.<int,int>;

        public function start():void {
            worker = new Worker.<int,int>(Counter, onReply, onFailure);
            worker.post(4);  // Request 1
            worker.post(3);  // Request 2
            worker.close();
        }

        private function onReply(id:uint, total:int):void { trace(id, total); }
        private function onFailure(id:uint, stack:String):void { trace(id, stack); }
    }
}

interface CounterHandler { function onMessage(points:int):int; }

class Counter implements CounterHandler {
    private var total:int;
    public function onMessage(points:int):int { return total += points; }
}
```

The two replies print `1 4` and `2 7`. `post` returns the request ID after it snapshots the
input. Callbacks run on the owner during Godot's frame update. `drain()` polls for completed replies
when you drive the interpreter yourself. `close()` stops new posts and lets accepted messages finish.
A thrown error reaches `onFailure` with its request ID and AS3 stack. The next message can still run.

### Run a one-off job

Pass a named synchronous static AS3 method or package function to `Task.run`. Its arguments are
snapshotted before the call returns. Await the resulting `Task.<T>` to get its declared return type,
or catch its error on the owner. A `void` job returns a bare `Task`.

```actionscript
private static function sum(samples:Vector.<int>):int {
    var total:int = 0;
    for each (var sample:int in samples) total += sample;
    return total;
}

private async function updateScore():void {
    var job:Task.<int> = Task.run(sum, new <int>[8, 13, 21]);
    trace(await job);  // 42
}
```

`Task.workers` reports the pool's maximum number of concurrent jobs. The pool reuses up to four
workers and queues additional jobs. A host with zero worker lanes runs queued jobs on the owner when
it polls. Call `job.cancel()` to request cancellation. Awaiting a cancelled job raises `Cancelled`.
Workers have private AS3 state and can read plain static constants. Scene nodes stay on the main
thread. The desktop Godot calls available to workers are listed below.

On a same-memory native target, a job can take the storage of a large numeric vector at its last
use. The caller must own every reference to that vector and have no later access. Keeping a
reference in a field or using the vector after submission preserves a separate caller copy.
A job can also return its exclusively owned AS3 object graph directly to the caller, preserving
references between its objects. Independent browser workers serialize the snapshot across Wasm
memories. These transfers are automatic.

### Share work across indices

`Parallel.each(count, body)` runs each index from zero through `count - 1` and returns when all
iterations finish. On native desktop the runtime distributes indices across a thread team. A Web
export with independent Wasm memories executes the loop serially. In either case the caller waits.

```actionscript
import kumikae.concurrent.AtomicInt;
import kumikae.concurrent.Parallel;

var heights:Vector.<int> = new Vector.<int>(1024);
var finished:AtomicInt = new AtomicInt();
Parallel.each(heights.length, function(i:int):void {
    heights[i] = i * 3;
    finished.add(1);
});
trace(heights[100], finished.load());  // 300 1024
```

Use numeric vectors sized before the call. The checker permits each iteration to access its own
index, read captured numeric scalars, and update local numeric values or an `AtomicInt`.
`AtomicInt` holds a signed 32-bit integer, initially zero unless you pass a value to its constructor.
`load()` reads it and `store(value)` replaces it. `add(delta)` and
`compareExchange(expected, replacement)` return the previous value. The latter writes only when
the previous value equals `expected`.

### Choose a worker payload

Use `Task.supportsWorkerType(name)` to check a built-in capability, for example
`Task.supportsWorkerType("Image")`. The query accepts the short type names in the table.
The checker determines which user-declared message classes and typed vectors can cross the boundary.

| Payload | Desktop Godot | Godot Web with independent workers |
|---|---|---|
| `Boolean`, `byte`, `int`, `uint`, `Int64`, `float`, `Number`, `String` | Copied | Copied |
| `Array`, `Object`, typed AS3 message classes and vectors of supported elements | Copied, preserving AS3 object aliases and cycles | Same |
| `AtomicInt` sent to a worker or job | Shares its atomic counter | Rejected in both directions |
| `Vector2`, `Vector3`, `Color`, Godot packed arrays | Copied by value | Unavailable |
| `Image`, `AStar2D` | A job can return its own resource. Persistent workers can also exchange RGBA8 image snapshots without mipmaps. | Unavailable |

A desktop worker can construct vectors and colors, access their components, and call `length()` on
`Vector2` and `Vector3`. Packed arrays can be constructed, read and updated in a worker. A job can
build a private `AStar2D` graph with `addPoint` and `connectPoints` and return `getIDPath` or
`getPointPath` as a packed array. Job arguments must contain data. Passing a Godot reference object
such as an `Image`, even inside an AS3 collection, raises an error.

Desktop jobs can use these engine services.

| Service | Available calls |
|---|---|
| `Time`, `OS` | `getTicksMsec`, `getTicksUsec`, `getProcessorCount` |
| `Geometry2D`, `Geometry3D` | `getClosestPointToSegment` on either, `isPointInCircle` on `Geometry2D` |
| `Marshalls` | `utf8ToBase64`, `base64ToUTF8`, `rawToBase64`, `base64ToRaw` |
| `ResourceLoader`, `FileAccess`, `DirAccess` | `hasCached`, `fileExists`, `dirExistsAbsolute`, respectively |

For CPU image generation, use `Image.createEmpty(w, h, false, Image.FORMAT_RGBA8)`,
`fill`, `setPixel`, `getPixel`, `getWidth` and `getHeight`. The caller receives the same worker-created Godot
`Image` and can create a texture for the scene. A result can refer to the same resource more than once. On Web, a job can instead return pixel bytes in a
`Vector.<byte>` for the owner to pass to Godot. The Web worker needs neither shared memory nor a
`SharedArrayBuffer`.
