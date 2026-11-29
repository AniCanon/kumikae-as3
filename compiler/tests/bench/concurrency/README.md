# Godot concurrency benchmarks

The ten AS3/C# pairs run in the same macOS release export on the same Godot .NET template. The third column loads the AS3 program compiled to native C++. The runner checks the checksum in every timed iteration and checks that Godot loaded native code when requested.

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
| JobResult | Produce a million doubles on a worker, receive the result and verify its length and endpoint values. |
| ParallelSaxpy | Perform a parallel element-wise `y[i] = 2*x[i] + y[i]` over a million doubles. Input preparation happens outside the timed interval. |

`EmptyFrame` provides a quiet-frame baseline alongside `PendingAwaits`. For both rows the runner also samples the entire Godot process's resident size using `ps`, before and after setup, and reports the difference in KiB. This includes runtime and allocator activity. It is a process measurement, so repeat it across fresh processes before drawing conclusions about the cost of each wait.
