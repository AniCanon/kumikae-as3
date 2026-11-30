# Godot concurrency benchmarks

The AS3/C# pairs run in the same macOS release export on the same Godot .NET template. The third column loads the AS3 program compiled to native C++. The runner checks the checksum in every timed iteration and checks that Godot loaded native code when requested.

Build the desktop GDExtension and `kas3c`, install Godot .NET 4.7 with its matching macOS export templates, and use the local NuGet packages listed in the language benchmark. Run from the repository root.

```sh
KAS3_GODOT_DOTNET=/path/to/Godot_mono.app/Contents/MacOS/Godot \
  python3 compiler/tests/bench/concurrency/run.py \
  --kas3c compiler/build-godot/kas3c --keep /tmp/kas3-concurrency-benchmark
```

Each process warms up three iterations and measures nine. The runner prints their median in microseconds, starts a new process for each case and mode, and rotates mode order across three runs. `--samples`, `--warmup`, `--runs`, `--cases AwaitSignal,Jobs` and `--modes cs,as,native` select shorter or longer experiments. Use the median of each mode's three run medians when comparing results. Fixed simulation steps remove display frame pacing. Intervals that span a Godot frame include the cost of that frame.

| Case | Work per measured iteration |
|---|---|
| AwaitDone | Await 20,000 immediately completed integer calls. C# uses a completed `ValueTask<int>`. |
| AwaitSignal | Register 2,000 listener objects, emit once, count inline resumes and verify every listener ran. |
| AwaitChain | Start 1,000 chains of eight async calls with a zero-duration game timer at the bottom, then collect and sum. |
| PendingAwaits | Leave 50,000 waits on an untriggered signal and measure quiet frame intervals. Verify the increase in connected listeners after timing. |
| Generator | Sum 20,000 yielded integers. |
| StreamItems | Sum 20,000 integers from an async stream that can supply every item immediately. |
| SignalStream | Set up 2,000 long-lived readers. Emit once and count deliveries to all readers in each iteration. C# awaits the next Godot signal on each trip through its loop. |
| Jobs | Dispatch 1,000 isolated `Task.run` calls, each computing `n + 1`, then await all results. C# uses `Task.Run` and `WhenAll`. |
| JobInput | Submit a private million-double vector, read its endpoints on a worker and verify the delivered sum. |
| JobResult | Produce a million doubles on a worker, receive the result and verify its length and endpoint values. |
| ParallelSaxpy | Perform a parallel element-wise `y[i] = 2*x[i] + y[i]` over a million doubles. Input preparation happens outside the timed interval. |

`EmptyFrame` provides a quiet-frame baseline alongside `PendingAwaits`. For both rows the runner also samples the entire Godot process's resident size using `ps`, before and after setup, and reports the difference in KiB. This includes runtime and allocator activity. It is a process measurement, so repeat it across fresh processes before drawing conclusions about the cost of each wait.

## Integrated desktop release

On an Apple M5 Pro with Godot .NET 4.7.2, build `2854c7e3` ran all 12 cases in C#, interpreted
AS3 and generated native AS3. Times are microseconds. Each cell is the median of three fresh
process medians, with three warmups and nine measured iterations per process. The runner rotated
the execution order. All 108 processes returned the expected results.

| Case | C# | AS3 interpreter | AS3 native |
|---|---:|---:|---:|
| AwaitDone | 29 | 784 | 9 |
| AwaitSignal | 14,344 | 1,387 | 1,064 |
| AwaitChain | 2,883 | 3,766 | 2,644 |
| EmptyFrame | 2 | 2 | 3 |
| PendingAwaits | 2 | 2 | 2 |
| Generator | 56 | 2,135 | 22 |
| StreamItems | 504 | 3,640 | 96 |
| SignalStream | 14,130 | 873 | 556 |
| Jobs | 519 | 259 | 283 |
| JobInput | 192 | 44 | 42 |
| JobResult | 647 | 474 | 282 |
| ParallelSaxpy | 435 | 351 | 341 |

A longer run compared C# and native AS3 across seven pairs of fresh processes, alternating their
order. Each process measured 21 samples after five warmups for the chain and job workloads.
The 1,000 suspended chains took **2,658 µs in native AS3 and 2,926 µs in C#**. The 1,000 small
jobs took **284 µs and 467 µs**, respectively. Every sample verified its result.

With 50,000 signal listeners, both native AS3 and C# measured **2 µs per quiet frame**, the same
as their empty scenes. This comparison used 101 frames after 15 warmups in each of seven
processes per language and scene. The median increase in resident memory during registration
was 21,504 KiB in native AS3 and 22,896 KiB in C#.

Earlier full runs measured 1,000 small jobs at 529 µs in native AS3 and 498 µs in C# on
`56ecc4cf`, 439 and 464 µs on `b4c2e519`, and 304 and 372 µs on `98d5b4ee`.
The small-job comparison below alternates two AS3 builds on the same export.

### Existing games and generated C++

The original 11 native frame workloads, including the empty frame, produced identical checksums
in independently built release exports. The comparison exposed extra work releasing the immediate
values held by AS3 arrays. In six balanced rounds of 3,000 measured frames, `ArrayConversion`
took 225 µs on the original release, 239 µs on the async branch before the fix and 216.5 µs
afterwards. The two async hosts loaded the same generated program library.

Repeated paired runs of the node, signal traffic, NBody and Saxpy scenes varied between processes.
The short signal traffic runs showed a 2.7% median paired increase. A 5,000-frame check measured
1,756 µs on the original export and 1,685 µs on the patched export. These samples could not
establish a repeatable regression in those scenes.

The raw source check covers 944 combinations of pre-existing programs and C++ output modes.
Against release `29820399`, eight comparisons differ in one program fingerprint each. The two
affected Godot fixtures use constants whose source location now points to the AS3 expression.
For example, moving a constant expression four columns within one line leaves its native
instructions and line numbers unchanged. The module fingerprint distinguishes the two AS3 source
maps so Godot can reject a library built for the previous map. Against the same release with that
independent location fix, all 4,688 generated files match.
The [compiler test guide](../../README.md) includes the offline comparison command.

## First release measurement

On an Apple M5 Pro with 18 logical CPUs, Godot .NET 4.7.2 and .NET SDK 10.0.107, the initial signal-stream implementation (measured at `c55df545`, integrated in `5210c4b4`) produced the following times. Each cell is the median of three independent process medians, in **microseconds**. Each process ran three warmups and nine measured iterations. All 99 case/mode runs produced their expected checksums. Other activity on the host can change the timings.

| Workload | C# | AS3 interpreter | AS3 native |
|---|---:|---:|---:|
| AwaitDone | 32 | 3,980 | 5,378 |
| AwaitSignal | 14,440 | 1,718 | 1,498 |
| AwaitChain | 2,949 | 4,214 | 3,677 |
| EmptyFrame | 2 | 2 | 2 |
| PendingAwaits | 2 | 24 | 25 |
| Generator | 61 | 2,086 | 25 |
| StreamItems | 524 | 5,171 | 3,800 |
| SignalStream | 14,558 | 1,152 | 684 |
| Jobs | 538 | 4,334 | 4,295 |
| JobResult | 684 | 21,578 | 20,962 |
| ParallelSaxpy | 402 | 20,434 | 23,105 |

Adding 50,000 pending signal waits increased the process RSS by **22,768 KiB** for C#, **47,232 KiB** for the AS3 interpreter and **47,856 KiB** for AS3 native. The empty setup changed RSS by 16 KiB, 0 KiB and 0 KiB respectively. The Jobs case submitted all 1,000 requests to a four-lane AS3 worker pool. These runs measured submission through collection, without instrumenting individual thread occupancy.


After the compiler gained a scalar fast path at `f6c49770`, the same `AwaitDone` workload took
**6 µs** in native AS3, **1,110 µs** in the interpreter and **42 µs** in C#. These are medians of
three process medians with the same warmup, sample count and checksum as the baseline. A direct
await of a private or static scalar leaf avoids creating a task and preserves the cancellation check.
The native compiler can inline the arithmetic in this loop. Calls through a virtual method and tasks
stored for later still use the full task representation.

The checked block implementation for straight-line `Parallel.each` arithmetic reduced ParallelSaxpy to **373 µs** in the interpreter and **353 µs** in native AS3. C# measured **450 µs** in the same three-run comparison. The AS3 fast path requires full-length Number vectors, an unchanged index and operations it can execute across independent elements. Other callbacks retain the worker interpreter's ordinary range checks and error locations.

## Immediately yielding streams

A stream body with no suspension sites runs its next step synchronously. Consecutive successful
reads reuse the same fulfilled Boolean task. A fulfilled await reads its typed result directly
when the caller has no pending cancellation. Failed reads retain their own task and AS3 error.

In four alternating pairs of macOS Godot 4.7.2 release exports, each process ran three warmups and
nine measured samples of the 20,000-item `StreamItems` case. The median of the four process
medians fell from **3,508 to 92 µs** in generated AS3 and from **5,115.5 to 3,384 µs** in the
interpreter. C# measured 515.5 and 510.5 µs in the corresponding exports. Each run checked the sum
of 199,990,000.

## Short jobs on the Godot worker pool

On the same macOS Godot 4.7.2 .NET release template, the 1,000-job case took a median of 6,065 µs in generated AS3 when each lane waited for the game thread to dispatch its next job. Letting active lanes claim queued jobs and reaping host tickets once per drain brought that median to 617 µs. Interpreted AS3 took 703 µs and C# took 455 µs in the latter run. Each figure is the median of three process medians, with three warmups and nine checked samples per process. A CPU sample of the earlier submission path showed repeated engine task submissions and thread wakeups while the AS3 caller was still filling the queue.

## Worker vector initialization

The JobResult worker initializes a million doubles with `data[i] = i`. The original worker spent its
time interpreting the body and increment for each element. The runtime now recognizes numeric loops
that fill their own index with that index or a repeated scalar. It processes a block within the
interpreter's existing statement budget so it can still service cancellation and time limits.
That build copies the eight-million-byte result between heaps and verifies the length
and endpoint values after delivery.

On the same Apple M5 Pro and Godot .NET 4.7.2 setup, four fresh process pairs alternated the
extension at `6de47779` and the extension with `dadd5691` (integrated in `e2b1681e`) in one release export. Each process
ran three warmups and nine measured iterations. The table gives the median of its four
process medians in microseconds. The C# workload ran once per pair.

| JobResult | Before | After |
|---|---:|---:|
| AS3 with interpreted caller | 19,819.5 | 768 |
| AS3 with generated native caller | 19,550.5 | 751.5 |
| C# reference | 644.5 | 644.5 |

The two AS3 rows use the same isolated worker interpreter. The result describes this initialization
loop plus delivery on one machine. To repeat the workload for a build, run the command above with
`--cases JobResult --runs 4 --warmup 3 --samples 9`.

## Native job ownership transfer

On an Apple M5 Pro, four pairs of fresh Godot .NET 4.7.2 release processes ran JobResult under
`174071f6` and `a7708a00`. Process order alternated. Each reported the median of nine verified
iterations after three warmups. Transferring the completed eight-million-byte vector reduced the
median of the four process medians from 1,052 to 774 µs for an interpreted caller and from 1,080.5
to 766.5 µs for a generated native caller. Both used the isolated worker interpreter in these builds.
The timing includes vector allocation, initialization, execution and delivery through the main frame.

A separate JobInput comparison used the same export, AS3 program and extension sources, with native
input handoff enabled or forced to copy. The worker read two endpoints of a newly allocated, mostly
untouched million-double vector. With the same four-pair, three-warmup and nine-sample protocol,
end-to-end time fell from 350.5 to 52.5 µs with an interpreted caller and from 317 to 46 µs with a
generated caller. C#'s reference median was 220.5 µs. This measures sparse input submission through
delivery. Repeat with `--cases JobInput`.

## Pending signal registration memory

On Godot .NET 4.7.2 and Apple M5 Pro, four alternating pairs of fresh release processes compared
`79d91f19` with compact signal registrations. Each process verified 50,000 live Godot listeners.
The median process RSS increase after setup was **35,600 → 23,896 KiB** for interpreted AS3 and
**35,624 → 23,704 KiB** for generated AS3. C# used **22,752 KiB** in the same comparison.
RSS includes the Godot process, its allocator and script frames. Separately, the time to resume the
2,000 listeners in AwaitSignal fell from 1,554 to 1,359 µs in the interpreter and from 1,209.5 to
1,142 µs in generated AS3. Each timing is the median of four process medians with three warmups and
nine checked samples. Repeat with `--cases PendingAwaits,AwaitSignal --runs 4 --warmup 3 --samples 9`.

## Frame timing on Web

Build the Web runtime and host Godot extension, then run from the repository root, substituting the
path to your Chromium executable.

```sh
python3 compiler/tests/bench/concurrency/web_frames.py --chrome "/path/to/chrome" \
  compiler/build-web/out/libkas3_godot.wasm compiler/build-web/kas3_worker.js
```

The release export uses the regular typed Worker API on a single-threaded Godot Web template.
The same AS3 handler generates a 1 MiB terrain tile inline and on one persistent browser worker.
Four warmup pairs precede twelve measured pairs in alternating order. Both paths verify every
output byte with an Adler-32 checksum after timing. Delivery ends when the scene sees the result.
The first measurement starts at worker construction and ends when Godot observes a one-byte reply. It reports elapsed time, the longest gap between scene callbacks and the number of callbacks observed. This separates first use from the terrain runs below. Add `--isolated` to the benchmark command to measure a cross-origin-isolated page. Each invocation uses a fresh browser profile.

Frame gaps measure wall time between scene callbacks, including the callback after delivery.

On an Apple M5 Pro, Chrome 158.0.8127.37 running a Godot 4.7.2 release export produced the following timings. Each hosting mode used one fresh browser profile.

| Hosting | First one-byte worker reply | Median tile delivery, inline / worker | Worst frame gap, inline / worker |
|---|---:|---:|---:|
| Ordinary | 50.20 ms | 107.10 / 133.40 ms | 108.60 / 17.60 ms |
| Cross-origin-isolated | 47.52 ms | 108.85 / 133.30 ms | 117.03 / 17.66 ms |

For this 1 MiB tile, the extra time to receive a worker result bought shorter gaps between frames. The median paired delivery differences were +26.25 ms and +24.18 ms respectively. Cold timings are single observations and include six Godot frame callbacks in each run.

## General async frame reuse

The standalone `FrameReuse.as` benchmark stores and awaits 200,000 tasks returned by a virtual
method. Its conditional timer path suspends 98 calls. Every run must print `26193856`.
Run `python3 compiler/tests/bench/run_native_bench.py compiler/build --against <baseline-build> --runs 12`
to compare generated executables from two builds.

On an Apple M5 Pro, two warmups followed by twelve alternating fresh processes per release build
gave these median whole-process times against `174071f6`. Generated code measured 42.73 ms before
and 40.11 ms with reuse. The interpreter measured 44.62 ms before and 43.34 ms with reuse.
In a separate native run, counting `calloc(1, 104)` calls for the generated frame size gave 200,001
before and 3 with reuse. The checksum matched in both. The bounded pool reuses retired memory
while tasks with overlapping lifetimes still occupy different blocks.

## Direct signal waits

Three alternating pairs of release exports on the same Apple M5 Pro compared the original signal
task at `f863d5eb` with direct signal suspension at `c3df0452`. Each measured process ran three
warmups and nine iterations using `--cases AwaitSignal,PendingAwaits`. Medians across the three
process medians for 2,000 listeners fell from 1,766 to 1,377 µs in the interpreter and from
1,533 to 1,100 µs in native AS3. With 50,000 listeners left waiting, the increase in resident
memory fell from 47,392 to 35,552 KiB in the interpreter and from 47,520 to 35,584 KiB in
native AS3. Quiet-frame medians were 24 and 29 µs in the interpreter and 24 µs in both native
builds.

## Stack-first direct awaits

`StackFirst.as` directly awaits a private function 200,000 times. The function computes a local
before a conditional timer, suspends on 98 calls and returns a checksum of 26,193,856. The
standalone native benchmark runner above includes it alongside the virtual-call frame reuse case.

Against the direct-signal build at `f0a70a7b`, two warmups and twelve alternating release
processes per version on the same Apple M5 Pro gave **37.39 to 5.30 ms** for generated native
AS3 and **49.36 to 27.16 ms** for interpreted AS3. These are whole-process medians. The native
ranges were 36.01–54.66 ms before and 3.84–7.39 ms after. Both modes verified the checksum.

## Small scalar jobs

The `Jobs` case times submission, worker execution, result delivery and collection of all 1,000
results. Local workers can carry a single numeric or Boolean argument and a scalar reply inline
in the queued message. Independent-memory browser workers encode the same values into bytes.

On an Apple M5 Pro with Godot .NET 4.7.2, five pairs of fresh release processes compared
`6fb5f244` with compact scalar messages at `c9dd458d`. Each process ran four warmups and fifteen
measured batches. The order of the two builds and of the two AS3 modes alternated. The median
of the process medians fell from **757 to 549 µs** for interpreted AS3 and from **819 to 549 µs**
for native AS3. C# measured **513 µs**. The five native process medians ranged from 590 to 846 µs
before and from 502 to 596 µs after. The C# range was 354 to 629 µs.

A separate seven-pair experiment bypassed the native interpreter call used to submit a scalar
job. After five warmups and 21 measured batches per process the median native time changed from
445 to 437 µs. Three of the seven pairs differed by 2–4 µs. The runtime keeps the shared
submission path.

Seven further pairs compared the scalar-message build with recycling plain Task blocks and
storing a child's first group subscription inline (`523cb919`). Five warmups and 21 measured
batches per process gave **420 to 406 µs** for interpreted AS3 and **450 to 439 µs** for native
AS3. Native medians ranged from 441 to 527 µs before and 433 to 450 µs after. C# measured
**359 µs** with a 218–459 µs range. A separate native allocation count over the same 26 batches
found 30,420 calls to `calloc(1, 64)` before and 5,395 after. That process-wide counter includes
other allocations of the same size. Every measured batch returned 500,500.

On the native Godot pool, a lane now takes up to eight requests while it holds the shared queue
lock. Another lane can take any unstarted requests behind a long-running job. A completed
request can reach the game thread while the others in the batch are still running.
In seven paired release processes per build, with five warmups and 21 timed batches per process,
the 1,000-job median changed from **439 to 283 µs** in native AS3 and from **406 to 256 µs** in
interpreted AS3. All seven pairs improved. Native AS3 process medians with the new queue ranged
from 280 to 286 µs. C# measured 467 µs with a 410–493 µs range. Every batch returned 500,500.

## Persistent worker handlers

`WorkerMailbox.as` sends 128 numbered messages to one typed worker. Each message mixes its
input with the handler's saved state using 8,192 rounds of xorshift. The caller checks FIFO
delivery and adds each reply to a checksum of 3,758,542,861. The standalone native benchmark
runner includes this workload.

A headless macOS release export of Godot 4.7.2 on an Apple M5 Pro ran the same mixer with one
worker kept alive across batches. The game polled replies on process frames at uncapped
`--fixed-fps 60`. It timed from posting the first request through receiving the final reply
with `Time.get_ticks_usec()`. Seven pairs of fresh processes alternated the order of two
runtime builds using the same generated game library. Each process ran three warmup batches
and seven measured batches, resetting the mixer seed at the start of each batch.

The median of the process medians was **50.251 ms** with the interpreted worker in
`9ab9bb0a` and **1.667 ms** with the native handler. The respective process medians ranged
from 41.925 to 52.725 ms and from 1.521 to 1.846 ms. All batches produced the same checksum.
These times cover the desktop mixer workload and its message delivery.


## Stored results and interface dispatch

`MaterializedTasks.as` keeps 64 completed tasks in a vector and reads them in reverse order.
Across 200,000 calls, every process must print 6,500,000. A pre-existing completed task from a
six-argument sum retained its result of 21 and its completion order through a reload into the
new compiler’s layout. On Apple silicon the macOS allocator reported 128 bytes for the original
object and 80 bytes for its migrated copy. Those sizes describe that particular function.

On an Apple M5 Pro, whole-process medians for `9ab9bb0a` and `6db5f071` were 66.94 and
53.19 ms in the interpreter and 26.88 and 25.09 ms for generated AS3. Each number is the
median of 16 process runs after two warmup pairs. Build order alternated, and every checksum
was checked. The native ranges overlapped.

`AwaitDispatch.as` calls scalar and occasionally suspended implementations through an interface,
400,000 calls in total. Each mode ran eleven before/after pairs, and every process printed 51,587,712. Native medians
were 68.41 and 25.73 ms, and interpreter medians were 129.99 and 57.25 ms.
Run the native comparison from the repository root.

```sh
python3 compiler/tests/bench/run_native_bench.py compiler/build --against /path/to/baseline/build --only MaterializedTasks.as --runs 16
python3 compiler/tests/bench/run_native_bench.py compiler/build --against /path/to/baseline/build --only AwaitDispatch.as --runs 11
```

`PolymorphicAwait.as` alternates two concrete implementations at the same class and interface
call sites. Out of 400,000 directly awaited calls, 98 take a timer suspension. Thirteen alternating
release process pairs after two warmup pairs on the same Apple M5 Pro compared the original
dispatch at `096b71ca` with the await entries. The whole-process median was **54.99 to 27.00 ms**
for generated AS3 and **94.75 to 59.38 ms** for the interpreter. Every process returned 51,587,712.
A separate instrumented native run counted construction of the two callee Task classes, including
reuse of pooled blocks. The count fell from 400,000 to 98. Run the paired native benchmark with
`--only PolymorphicAwait.as --runs 13`.


## Optional arguments and exception cleanup

`OptionalAwait.as` calls a method with an omitted argument 200,000 times. Every call increments a
counter in `finally`, and 98 calls wait on a timer. The expected output is `26093856 200000`.
On an Apple M5 Pro, the following whole-process medians compare `096b71ca` with the integrated
compiler at `bedb1d6e`. Each row uses eleven alternating process pairs after two warmup pairs.
Every process produced its expected checksum.

| Workload | Native before | Native after | Interpreter before | Interpreter after |
|---|---:|---:|---:|---:|
| Optional argument with `finally` | 17.78 ms | 4.68 ms | 63.96 ms | 31.18 ms |
| Direct calls through different overrides | 54.16 ms | 26.83 ms | 109.46 ms | 65.75 ms |
| Store and read completed Tasks | 24.38 ms | 23.01 ms | 49.27 ms | 51.99 ms |

The stored-Task ranges overlapped in both execution modes. Each stored Task still has its own
identity. For the optional-argument workload, the native process ranges were 17.25–20.18 ms
before and 4.25–5.20 ms after. Repeat the native comparison from the repository root.

```sh
python3 compiler/tests/bench/run_native_bench.py compiler/build --against /path/to/baseline/build --only OptionalAwait.as --runs 11
```
