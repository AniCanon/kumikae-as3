# Performance

The goal is for AS3 compiled to native code to match or beat Godot C#. This page shows the current numbers,
how they're measured, and the techniques behind them.

## Results

Median frame time in microseconds, lower is better. Each benchmark is the same program written in AS3 and in
C#, run in a release export of Godot 4.7 on macOS (Apple silicon).

| Benchmark | What it stresses | C# | AS3 native | AS3 / C# |
|---|---|---|---|---|
| `move_nodes` | One script moves 20,000 nodes | 891 | 889 | 1.00x |
| `per_node_process` | A script on every node | 2,452 | 2,171 | 0.89x |
| `signal_traffic` | 20,000 signals a frame | 1,593 | 1,531 | 0.96x |
| `ray_queries` | Physics ray queries | 2,049 | 2,078 | 1.01x |
| `array_conversion` | Arrays handed to Godot | 460 | 326 | 0.71x |
| `nbody` | Floating-point math on objects | 95 | 90 | 0.95x |
| `sieve` | Integer arrays | 574 | 532 | 0.93x |
| `saxpy` | Number arrays | 438 | 314 | 0.72x |
| `shapes` | Overridden methods | 166 | 90 | 0.54x |
| `alloc` | 20,000 short-lived objects a frame | 111 | 110 | 0.99x |

Read the table with these limits in mind:

- **Measured on 2026-11-18 in one sitting, on a machine doing other work** (a load average of 4). Each
  number is the median of five runs, C# and AS3 turn and turn about. Run-to-run spread is larger than
  several of the differences. Treat anything between 0.9x and 1.1x as level.
- **Medians hide C#'s collector.** On `alloc`, C#'s slowest frame in a hundred takes 588 µs, more than five
  times its median. Native AS3's takes 131 µs.
- **These ten frame benchmarks have been measured on macOS on Apple silicon.**

### Comparisons with integer offsets

Standalone native benchmarks on an Apple M5 Pro, comparing the earlier signed-successor optimization
with the general offset comparison. Each time is a median of 15 whole-process runs after warm-up,
alternating the two binaries and checking their output.

| Workload | Earlier compiler | General offset comparison |
|---|---:|---:|
| Weighted minimum scan | 47.6 ms | 37.8 ms |
| Overlapping translated intervals | 9.4 ms | 8.2 ms |
| Unsigned deadline scan | 8.7 ms | 8.6 ms |
| Existing arithmetic loop | 4.3 ms | 4.5 ms |
| Existing vector workload | 4.5 ms | 4.3 ms |

The weighted scan improved by more than its run-to-run spread. The other four median differences were within their spreads. The first three workloads are in
`compiler/tests/bench` as `WeightedScan.as`, `IntervalOverlap.as`, and `DeadlineScan.as`.
Compare builds with `run_native_bench.py <build> --against <earlier-build> --only <workload.as>`.

### Async and worker performance

The paired concurrency suite measures frame time with 50,000 waiting tasks, ready awaits, signal
delivery, streams, job dispatch, vector transfer and indexed parallel loops. It validates the result of every timed iteration. Measurements distinguish the
interpreted and generated AS3 callers, compare both with C# in the same release export, and
report the process memory used by 50,000 waiting listeners. The Web frame benchmark measures
the longest gap between game frames while a dedicated worker generates terrain. [Measurements and commands](../compiler/tests/bench/concurrency/README.md).

Directly awaiting an AS3 call lets the callee start in ordinary registers. If it returns immediately,
the caller can take its result without constructing a child Task. This works with default
arguments and across many `try`/`finally` blocks. A pending operation, an active child that needs
cancellation, or a Godot callback that could free the owner can require a frame. Once the program
stores or passes a Task, its identity and result remain observable. The compiler retains just the
registers needed at a suspension point. [IR lowering](../compiler/ir/README.md).
[Kotlin coroutine calling convention](https://kotlinlang.org/spec/asynchronous-programming-with-coroutines.html#continuation-passing-style).

A directly awaited interface or base-class method uses the receiver’s actual override. If every
possible receiver calls the same body, the compiler can call that body directly. The analysis
includes classes Godot could instantiate from a scene, and reload rebuilds the dispatch tables.
[Dean, Grove and Chambers, *Optimization of Object-Oriented Programs Using Static Class Hierarchy Analysis*](https://dada.cs.washington.edu/research/tr/1994/12/UW-CSE-94-12-01.pdf).

A persistent worker owns its handler whether it executes native instructions or AS3 bytecode.
Messages cross heaps as snapshots, preserving aliases within a message. This keeps isolation
independent of the compiler’s choice of executor. Kilim studies a related ownership discipline for
messages between actors. [Srinivasan and Mycroft, *Kilim: Isolation-Typed Actors for Java*](https://www.cl.cam.ac.uk/~am21/papers/ecoop08.pdf).

On the Web, a cross-origin-isolated page can share the four bytes of an `AtomicInt` between
workers and still keep their Wasm heaps private. A synchronous `Parallel.each` must finish
its writes before the next AS3 statement runs. Browser windows cannot block in an atomic wait,
so the independent-worker export runs this loop locally. Use `Task.run` and `await Task.all(...)`
when the next step can wait for worker replies. [ECMAScript atomics](https://tc39.es/ecma262/multipage/structured-data.html#sec-atomics-object).
[Emscripten on browser main-thread blocking](https://emscripten.org/docs/porting/pthreads.html#blocking-on-the-main-browser-thread).

### Worker timing on iPhone

A signed Godot 4.7.2 release on an iPhone 17 Pro Max measured **4.176 ms** per batch of 128 typed
messages (range 1.970–4.720 ms). The same fixture in native Godot Play on an Apple M5 Pro measured
**2.279 ms** (2.229–2.546 ms). Both used the mixer in
[`WorkerMailbox.as`](../compiler/tests/bench/WorkerMailbox.as). A batch created a worker, sent all 128
messages, and drained its replies in order. Each message ran 8,192 rounds of integer arithmetic.
Every batch returned the same checksum of 3,758,542,861.

Each median comes from the first seven timed batches after three warmups in one app launch.
Godot's clock measured the entire AS3 batch inside the running game. This experiment covers a
short burst of native worker computation and delivery. Sustained frame times, power use, and
comparison with mobile C# still need measurements.

### Measure it yourself

The benchmarks are in [`compiler/tests/bench/languages/`](../compiler/tests/bench/languages). You need a
.NET build of Godot with export templates.

```bash
KAS3_GODOT_DOTNET=/path/to/godot-dotnet python3 compiler/tests/bench/languages/run.py
```

Two rules keep the comparison fair. Runs of the two languages alternate, so that load on the machine hits
both. And C# is measured only after .NET has finished optimizing the script: in its first few hundred frames
C# runs two to three times as many instructions as it settles to.

## Web export size

Coin Dash uses the interpreter in Web exports. These are complete release exports of the same game
with Godot 4.7.2 and Emscripten 7.0.0. Each compressed column sums the sizes of the individual
files a static host could serve with that encoding. One MiB is 1,048,576 bytes.

| Coin Dash release export | Raw MiB | gzip -9 MiB | Brotli -11 MiB |
|---|---:|---:|---:|
| Compiler included, stock engine (before the split, `13fd239b`) | 53.00 | 13.67 | 9.87 |
| Precompiled scripts, stock engine | 48.60 | 12.82 | 9.31 |
| Precompiled scripts, custom 2D engine | 34.98 | 10.23 | 7.68 |

In that comparison, the stock engine's `index.side.wasm` accounted for 42.04 MiB raw. Moving compilation to export time reduced the AS3 extension from 5,297,837 to 643,002 bytes and added 34,348 bytes to the game pack. With the concurrency runtime, the independent-memory AS3 extension measured 865,294 bytes after `wasm-opt -Oz` and 273,945 bytes with Brotli quality 11. Games that use workers also ship the matching worker JavaScript, which measured 565,310 bytes raw and 196,171 bytes with Brotli quality 11.
The custom 2D template reduces the engine module to 29.90 MiB raw. See the
[Web export instructions](godot.md#web-webassembly) for the features that template disables.

Export the same game into two empty directories, then compare them with the bundle benchmark.

```sh
python3 compiler/tests/bench/web_bundle.py path/to/new-export --against path/to/base-export --brotli
```

## Where the speed comes from

![The three kinds of call](diagrams/calls.svg)

A frame of script time splits into your code calling Godot, Godot calling your code, and your code calling
itself. Each has its own techniques.

### Compile the whole program ahead of time

The C++ backend sees every class in your program at once, and the platform's C++ compiler optimizes the
result. Nothing is compiled while the game runs, so there's no warm-up and the first frame is as fast as the
last.

- **A method call is a C++ call.** Calling a method of your own class never touches the engine.
- **Overridden methods are dispatched by comparing classes.** Because the program is closed, the compiler
  knows every class that can be behind a call. A method with one implementation becomes a direct call. A
  method with a few becomes a class comparison followed by a direct call, which the C++ compiler can
  inline. C# reaches the same result by guessing at run time.
- **Fields are C++ struct members.** The C++ compiler knows which field a write changes, so it keeps values
  in registers across a loop instead of reloading them.

### Call Godot directly

- **Typed calls, prepared once.** Each call into Godot is resolved to Godot's own function pointer the first
  time it runs. After that, arguments pass as plain values, with no boxing and no lookup by name. Values held
  in a handle (such as a `Color` constant or a `Rect2` field) are unboxed inline for the call, up to four
  omitted default arguments are filled from what Godot declares, and a `static const String` initialized to a
  single literal across the program reuses a cached `StringName`.
- **Signals go straight to the engine.** `emit()` calls Godot's emit function with values built where Godot
  reads them. A listener that receives exactly the types it declares is entered with no conversion.
- **Node handles are shared, not copied.** A script's reference to a node is one shared handle. The node
  behind it is cached, and Godot notifies the runtime when a node is freed, so the cache is never stale. A
  freed node is still an AS3 error, never a crash. Borrowed script-owner handles are flagged inline in the
  handle header rather than looked up in a side table, and cross-thread runtime atomics sit on their own
  cache line to avoid false sharing with the main thread.

### Keep values where they're used

- **`Vector2` values live inline.** A `Vector.<Vector2>` stores the values themselves, not a reference to
  each. It goes to Godot as a packed array in one copy.
- **Integer vectors use four bytes an element,** as a C# `int[]` does.
- **Numbers held as untyped values aren't allocated.** A `*` or `Object` that holds a number or a Boolean
  costs no allocation and no reference count.

### Count references only when needed

Objects are reference counted, which keeps frame times steady because memory is freed where it's dropped.
The compiler removes the counting where it can prove an object stays alive:

- An element read from a vector and used at once borrows the vector's reference.
- An object stored as the last thing done with it hands its reference over.
- Creating or dropping an object that holds only numbers and text is known to run no other code.

A collector frees objects that refer to each other in a cycle. It runs in short steps each frame, and skips
containers whose elements can't hold a reference.

## Keeping fast code correct

Every shortcut above rests on a fact the compiler has proved. Three checks guard those facts:

- **The same output on both back ends.** Every test program runs on the interpreter and as native code, and
  the outputs must match line for line.
- **Tests written to break the shortcut.** Each proof has a test program that would print a wrong answer if
  the proof were wrong: a method that removes its own receiver from the list being iterated, an override
  added in a subclass, a node freed in the middle of a call.
- **Sanitizers.** The test suite runs under address and undefined-behavior sanitizers, including the Godot
  extension loaded into Godot.

## The interpreter

The interpreter exists for development: no build step, and hot reload. It's several times slower than native
code and isn't meant for release builds.

## What's next

- Measure native AS3 on iOS and Android hardware, and extend native export to Windows and Linux.
- Larger Godot values (`Vector3`, `Color`) inline in vectors, fields and parameters.
- Threads.
