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

`Task`, `Sequence` and `Stream` can be written without imports. The cancellation type is
`kumikae.concurrent.Cancelled`. Its short name also works when a project has no other
`Cancelled` in scope. Import `Worker`, `Parallel` and `AtomicInt` from `kumikae.concurrent`. Godot types such as `Image` and `Color` stay in `godot`.

| What your game needs | AS3 |
| --- | --- |
| Wait for a timer or signal and let the game continue drawing | `await Task.delay(seconds)` or `await signal` |
| Compute one independent result off the main thread | `await Task.run(staticMethod, argument)` |
| Keep state on a dedicated worker and send it typed messages over time | `Worker.<Input,Output>` and a handler that implements `onMessage` |
| Run independent numeric updates while Godot continues processing frames | `await Parallel.eachAsync(count, body)` |
| Finish independent numeric updates before the next line executes | `Parallel.each(count, body)` |

An `async` method begins on the caller’s thread. Move expensive calculations into a job or a worker
handler to keep the game responsive. [Waiting, streams and cancellation](language.md#async-functions-and-streams).

### Build geometry in a job

Generate the packed vertices in a static worker function. A game script can await that job and use the result with Godot’s rendering and resource APIs on the main thread. The [runnable triangle example](../compiler/tests/godot_project/WorkerMesh.as) also checks the surface length and saves the mesh to disk.

```as3
var vertices:PackedVector3Array = await Task.run(buildTriangle);
var arrays:GodotArray = new GodotArray();
arrays.resize(Mesh.ARRAY_MAX);
arrays[Mesh.ARRAY_VERTEX] = vertices;
var mesh:ArrayMesh = new ArrayMesh();
mesh.addSurfaceFromArrays(Mesh.PRIMITIVE_TRIANGLES, arrays);
var result:int = ResourceSaver.save(mesh, path);
```

### Keep a worker alive

A `Worker.<Input,Output>` constructs one handler in a private execution context. Declare an
interface with a public `onMessage(value:Input):Output` method and implement it in a class that
can be constructed without arguments. The runtime calls that method once for each message, in order.

Attach the following `ScoreCounter.as` to a Godot `Node`. Each call to `addPoints` sends a
message to the same counter. The reply callback runs on the game thread.

```actionscript
package {
    import godot.Node;
    import kumikae.concurrent.Worker;

    public class ScoreCounter extends Node {
        private var worker:Worker.<Points,int>;

        override public function _ready():void {
            worker = new Worker.<Points,int>(Counter, onReply, onFailure);
            addPoints(4);
            addPoints(3);
        }

        public function addPoints(amount:int):uint {
            return worker.post(new Points(amount));
        }

        private function onReply(id:uint, total:int):void { trace(id, total); }
        private function onFailure(id:uint, stack:String):void { trace(id, stack); }
        override public function _exitTree():void { worker.close(); }
    }
}

class Points {
    public var amount:int;
    public function Points(amount:int) { this.amount = amount; }
}

interface CounterHandler { function onMessage(message:Points):int; }

class Counter implements CounterHandler {
    private var total:int;
    public function onMessage(message:Points):int {
        total += message.amount;
        return total;
    }
}
```

The two replies print `1 4` and `2 7`. A successful `post(message):uint` snapshots the input
before returning its request ID. Posting a message a host cannot transfer, or posting after
`close()`, throws on the caller. Godot delivers up to 64 replies per frame on the owner, rotating among mailboxes with ready replies. `drain()` polls for completed replies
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

`Task.workers` reports how many background jobs Kumikae can schedule concurrently. Other engine
work can occupy those lanes. On native Godot, `Task.run` and `Parallel.eachAsync` use up to four
low-priority lanes in the engine's `WorkerThreadPool`. Both `threading/worker_pool/max_threads`
and `threading/worker_pool/low_priority_thread_ratio` affect this budget. For example, a
four-thread pool with the default ratio of `0.3` admits one low-priority job. A ratio of
`0.75` permits up to three. In the independent Web export, the lanes are browser workers with private Wasm memories. A host with zero lanes runs
queued jobs on the owner when it polls. Call `job.cancel()` to request cancellation. Awaiting a cancelled job
raises `Cancelled`.
Workers have private AS3 state and can read plain static constants. Scene nodes stay on the main
thread. In a game compiled to native code, a job whose entire call chain passes the native
worker checks runs as generated code in its own context. Persistent workers can also run generated
code when their handler, constructor and static initialization paths pass these checks. Each
worker keeps one handler instance across messages. Other jobs and handlers, including those in
independent browser workers, execute in the isolated interpreter. The native Godot calls available to workers are
listed below.

On a same-memory native target, a job can take the storage of a large numeric vector at its last
use. Each numeric argument is checked independently. The caller must own every reference to that vector and have no later access. Keeping a
reference in a field or using the vector after submission preserves a separate caller copy.
A job can also return its exclusively owned AS3 object graph directly to the caller, preserving
references between its objects. A graph with other owners is copied. Independent browser workers
serialize snapshots across Wasm memories. These transfers are automatic.

### Share work across indices

Use `await Parallel.eachAsync(count, body)` to process numeric vectors in the background on
native targets and on Web pages with ordinary or cross-origin-isolated headers.

```actionscript
import kumikae.concurrent.Parallel;

var a:Vector.<Number> = positions;
var b:Vector.<Number> = velocities;
var gain:Number = 2;
await Parallel.eachAsync(a.length, function(i:int):void {
    b[i] = gain * a[i] + b[i];
});
```

The call snapshots captured scalars and numeric elements before returning its Task. Its
bounded worker lanes operate on disjoint ranges. Aliases in the loop body refer to the same
snapshot. Godot processes frames while the caller waits. A host with zero worker lanes
executes one range per scheduler drain. Copying inputs and publishing results use the owner
thread, which costs time in proportion to the data.

After every range succeeds, the owner publishes the elements whose stored bits changed.
Other elements retain their current values. If the owner resized a changed output or
modified one of those same elements while the loop was pending, the Task fails before
publishing any updates. Cancellation or a failed iteration also discards all updates.
A count of zero completes immediately. The inline callback accepts one `int` index and
returns `void`. Use numeric captures for `eachAsync`; its transactional updates exclude
`AtomicInt` operations.

`Parallel.each(count, body)` runs each index from zero through `count - 1` and returns when all
iterations finish. On native Godot, eligible ranges run on the engine worker pool. A Web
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
A secure, cross-origin-isolated Web page can share the same counter with jobs and persistent workers
even though each has its own Wasm heap. To enable this on your server, send the response headers
`Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp`.
In the JetBrains Web run configuration, **Enable cross-origin isolation** turns on both headers for the local preview. Third-party assets need CORS or a compatible cross-origin resource policy.

Check `Task.supportsWorkerType("AtomicInt")` at runtime. A counter used locally works on every export.
`load()` reads it and `store(value)` replaces it. `add(delta)` and
`compareExchange(expected, replacement)` return the previous value. The latter writes only when
the previous value equals `expected`.

### Choose a worker payload

Use `Task.supportsWorkerType(name)` to check a built-in capability, for example
`Task.supportsWorkerType("Image")`. Pass a short built-in type name such as `"int"`, `"PackedByteArray"` or `"AtomicInt"`.
Unknown names return `false`. The compiler checks a user-declared message class or a
`Vector.<T>` from its field or element types. The host checks values inside an `Array` or
`Object` at the point of transfer.

| Payload | Native Godot | Godot Web with independent workers |
|---|---|---|
| `Boolean`, `byte`, `int`, `uint`, `Int64`, `float`, `Number`, `String` | Passed by value | Passed by value |
| `Array`, `Object`, sealed AS3 message classes and vectors of supported elements | Isolated snapshots preserve AS3 object aliases and cycles. Jobs can move eligible inputs and results. | Serialized snapshots preserve AS3 object aliases and cycles |
| `AtomicInt` in a message or job | Both contexts share the counter | Workers share the counter on cross-origin-isolated pages. Other pages reject it when sending or receiving |
| `Vector2`, `Vector3`, `Color` and Godot packed arrays | Copied by value | Unavailable in the worker |
| `Image` | `Task.run` can return a job-created, exclusively owned image. `Worker.post` and its replies can carry RGBA8 image snapshots without mipmaps. | Unavailable in the worker |
| `AStar2D` | `Task.run` can return a job-created, exclusively owned pathfinding graph. | Unavailable in the worker |

Godot's supported packed values are `PackedByteArray`, `PackedInt32Array`, `PackedInt64Array`,
`PackedFloat32Array`, `PackedFloat64Array`, `PackedStringArray`, `PackedVector2Array`,
`PackedVector3Array`, `PackedVector4Array` and `PackedColorArray`. AS3 code imports their
classes from `godot`.
A native Godot worker can construct vectors and colors, access their components, and call `length()` on
`Vector2` and `Vector3`. Use the packed array methods `get(index)` and `set(index, value)` for indexed access in a worker. A job can
build a private `AStar2D` graph with `addPoint` and `connectPoints` and return `getIDPath` or
`getPointPath` as a packed array. A `Task.run` parameter declared as a Godot reference object, including `Image` or `AStar2D`,
fails the type check. A reference hidden inside an `Array` or `Object` raises an error when
the caller submits the job.

Native Godot jobs can use these engine services.

| Service | Available calls |
|---|---|
| `Time`, `OS` | `getTicksMsec`, `getTicksUsec`, `getProcessorCount` |
| `Geometry2D`, `Geometry3D` | `getClosestPointToSegment` on either, `isPointInCircle` on `Geometry2D` |
| `Marshalls` | `utf8ToBase64`, `base64ToUTF8`, `rawToBase64`, `base64ToRaw` |
| `ResourceLoader`, `FileAccess`, `DirAccess` | `hasCached`, `fileExists`, `dirExistsAbsolute`, respectively |

For CPU image generation, use `Image.createEmpty(w, h, false, Image.FORMAT_RGBA8)`,
`fill`, `setPixel`, `getPixel`, `getWidth` and `getHeight`. On a successful job, the caller receives the original
worker-created Godot `Image` and can create a texture for the scene. A result can refer to the same
resource more than once. On Web, return pixel bytes in a `Vector.<byte>` for the owner to pass
to Godot. Independent browser workers use transferable byte buffers and run without cross-origin
isolation.
