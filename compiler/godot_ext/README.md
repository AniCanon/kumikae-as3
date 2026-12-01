# `godot_ext/`: the Godot extension

The extension is a GDExtension that registers ActionScript 3 as a scripting language in stock Godot 4.7.
A `.as` file is then a script: it extends a Godot class, attaches to a node, and is called by the engine.
For how that looks to someone writing scripts, read [Using AS3 in Godot](../../docs/godot.md).

**Depends on:** `runtime/`, `vm/`, `backend_cpp/`, `ir/` and `src/`, and
[godot-cpp](https://github.com/godotengine/godot-cpp) for Godot 4.7. This is the only folder that includes
godot-cpp. Nothing here is included by another folder.

## Build and test

```sh
cmake -S compiler -B compiler/build-godot -DKAS3_GODOT_CPP=<path to godot-cpp>
cmake --build compiler/build-godot --target kas3_godot
python3 compiler/tests/run_godot.py compiler/tests compiler/build/kas3c
```

The library is written to `tests/godot_project/bin`. The tests need `godot` 4.7 on the `PATH`, or its path
in `KAS3_GODOT`. For iOS, run `tests/build_ios.sh`. For the Web (WebAssembly), run `tests/build_web.sh`.

godot-cpp is built as `template_release`, and Godot's editor loads that library too. godot-cpp compiles
nothing differently for the editor, so one library serves both.

## Files

| Files | Job |
|---|---|
| `register.cpp`, `language.h` | The entry point, and the script language Godot sees |
| `script_editor`, `script_highlighting.cpp`, `script_completion.cpp` | The Script editor's source saver, syntax highlighter and completion |
| `program` | The project's scripts: found, read, checked and lowered. Also the reload, and the collector's step each frame |
| `sources`, `watch.h`, `test_folders.h` | Where scripts are read from, when a file is read again, which folders hold tests, and extra `KAS3_TEST_SOURCES` directories loaded when `KAS3_TESTS` is set |
| `script`, `instance` | A script resource, and one object's script instance |
| `script_call.cpp` | Godot calling a function of a script object: arguments counted, checked and converted |
| `members` | What Godot reaches of a script by name: public fields, getters, setters and methods |
| `counted` | Script objects whose Godot object is reference counted, and a Godot object arriving where a script's class is declared |
| `godot_host`, `godot_handles.cpp`, `handles.h` | The interpreter's four host interfaces, implemented with Godot's calls. Handles on Godot's values |
| `godot_prepared.cpp`, `worked.h` | Each engine instruction resolved once when a program loads |
| `godot_source.cpp`, `godot_utility.cpp` | Constructors, constants, singletons, static methods, the clock, and Godot's global functions |
| `godot_signals.cpp`, `godot_emit.cpp`, `listeners.cpp` | Listening to a signal, emitting one, and listeners as the cycle collector sees them |
| `godot_untyped.cpp`, `godot_collections.cpp` | Untyped values to and from `Variant`, and AS3 collections handed to Godot |
| `godot_named.cpp` | What a Godot value has under an AS3 name, from the name table, for a value held untyped |
| `callable`, `bound_method.h` | A method as a Godot callable |
| `restart.cpp` | What a reload reports, and restarting the running scene |
| `ios_export` | Editor export plugin for iOS (native objects), Android (`libkas3_program.so`), macOS (`libkas3_program.dylib`), and Web (`res://.kas3/program.kas3`) |
| `web_reload` | In-browser source overrides and `kas3_web_reload` C API for WebAssembly hot reload |
| `native_program`, `shared_library` | [The program library](#the-program-library): found, loaded, checked, and given what it needs from Godot |
| `play_build`, `play_cache.h`, `toolchain.h` | [Building the program library on Play](#building-on-play) |

## How it works

The Attach Script dialog generates a class for the selected engine base. The editor validates open
buffers and resolves project definitions through the same incremental compilation as completion.
`script_callback.cpp` handles the editor's signal connection request and inserts the method before
the attached class's closing brace. Source compilation records class-level `[Tool]` metadata for
editor instantiation. Ordinary scripts use placeholders for Inspector properties.

The desktop Script editor registers an ActionScript syntax highlighter based on the front-end lexer.
For `async`, `await` and `yield`, the parser identifies the uses that introduce language constructs. An
ordinary AS3 field or local with the same spelling keeps its identifier color.
Completion uses a separate incremental compilation with open editor buffers overlaid on the project's
saved sources. It reads files through Godot. Saving or a filesystem change marks the saved sources for
refresh on the editor thread.
The editor turns compiler candidates into Godot's insertions at the caret. For generic type arguments and
interface or override stubs it checks the word CodeEdit replaces, preserves any matching text before it, and lets CodeEdit
merge a matching suffix after the caret. It offers these edits for a single caret with no selection.
Candidates that require a separate edit to the imports or existing modifiers need an LSP editor.

- **One program for each project.** Every `.as` file under the project is compiled together when the first
  script loads. If any fails to compile, the errors are reported once and no script loads.
- **The interpreter doesn't know Godot.** `vm/host.h` is the whole boundary. The extension implements its
  four interfaces with Godot's calls.
- **Godot's names come from Godot.** The generated name table says that `moveAndSlide` is `move_and_slide`.
  Nothing is worked out backward from the AS3 name.
- **Engine instructions are resolved once.** When a program loads, `prepare` finds what each engine
  instruction needs: an operator's evaluator for its operand types, a method bind, a property's accessors,
  a constant's value. Nothing is looked up by name while the program runs. An instruction that meets
  values of other types than expected falls back to a request by name.
- **One of Godot's methods as a function is Godot's own Callable** of the object and the method
  (`GodotHost::bind_method`), never a callable of the extension's. `godot_signals.cpp` notes each one a
  script adds as a listener, so that `numListeners` and `removeAll()` count it.
- **In the interpreter, a Godot value is boxed** in a handle (a `godot::Variant` the interpreter holds).
  A handle on an object that isn't reference counted, such as a node, is shared by everyone who copies it.
- **Calls can nest.** The engine calls a script, which calls the engine, which can call a script again,
  for as long as the thread's stack lasts. With the stack nearly used up, one more call is Error #1023.
- **The cycle collector runs in steps.** Once a frame it does a bounded amount of work. It runs to
  completion when Godot shuts down and when the program is unloaded. A reference-counted Godot object and
  its AS3 script object are one node to the collector.
- **Scripts are watched in a debug build.** When a file changes, the program is compiled again and the
  running game moves onto it. [Hot reload](../../docs/hot-reload.md) describes what a reload does.
  `vm/reload` does the move.

## Rules

- **A value from Godot is checked against the register's type before it's taken.** What doesn't fit is an
  AS3 error that names what gave it.
- **A name Godot needs is made once and kept** (`GodotHost::name`). No `StringName` is built for a call.
- **Files are read through Godot** (`FileAccess`, `DirAccess`, `res://`), never through the operating
  system's paths, because an exported game keeps its files in a pack. The one exception is the Play build's
  cache, which a C++ compiler reads.
- **AS3 runs on the main thread.** A call from another thread is refused with a message. A script instance
  that Godot frees on another thread is freed on the main thread, at the end of the frame.
- **Godot reaches a script's members by name only through `members.h`** (`find_member`), so that get, set,
  call and the member lists agree.
- **Every place that runs AS3 on a script object for Godot calls `hold_if_referenced` afterward**
  (`instance.h`). That's how a reference-counted object learns that AS3 holds it.
- **Never hand the same `Array` or `Dictionary` to two calls.** Godot may write to one it's given.
- **Every behavior is compared with GDScript's.** In `tests/godot_project/`, a driver prints what the AS3
  script gave beside what GDScript gives, and `tests/run_godot.py` checks that they agree.
- **Godot must not reload the extension while a game runs.** The host keeps a binding on each Godot object
  that generated code reads directly, to learn when the object is freed. The bindings last as long as the
  library does.

## Native iOS, Android and macOS exports

`ios_export` registers an editor export plugin for iOS, Android and macOS. It collects the AS3 paths a
preset selects, with the same test-folder rules and source ordering as the game, and compiles them with the
flags in `play_cache.h`.

- **iOS.** Once Godot writes the Xcode project, the plugin compiles one object for the device and one for
  the Simulator, and Xcode links the object for its destination into the app.
- **Android.** The plugin compiles `libkas3_program.so` for `arm64-v8a` with the Android NDK
  (`aarch64-linux-android24-clang++`) and packages it into the APK or AAB, beside `libkas3_godot.so`.
- **macOS.** The plugin compiles `libkas3_program.dylib` with Xcode's `clang++` for the preset's
  architectures, `arm64` and `x86_64` in one file for `universal`, and for the preset's oldest macOS
  version. Godot puts the library in the app's `Contents/Frameworks`, beside `libkas3_godot.dylib`, and
  signs it as it signs the extension. The macOS export runs on macOS only.

  Without Xcode or its command line tools, an Automatic release export builds no library, warns that the
  interpreter will run the scripts, and finishes. A preset set to Native fails the export instead. The
  plugin looks for the tools before it runs `xcrun`, so it never opens the window that offers to install
  them.

At run time, `native_program` finds the library beside the extension library. On macOS, a library named by
`KAS3_PROGRAM_LIBRARY` or in the project's `bin` folder comes first. See
[The program library](#the-program-library).

The default **Automatic** mode interprets debug exports and compiles release exports. Each of these presets
has the `actionscript/native_code` option: Automatic (2), Interpreter (0) and Native (1). Earlier iOS
boolean settings keep their original meaning. Native debug exports record constructor arguments for hot
reload. Release exports omit that bookkeeping.

## Web export (WebAssembly)

`tests/build_web.sh <path to godot-cpp>` compiles `kas3_godot` with Emscripten as a size-optimized
(`-Oz` + `wasm-opt -Oz`), single-threaded, runtime-only WebAssembly GDExtension side module
(`KAS3_RUNTIME_ONLY=ON`, written to `bin/web/libkas3_godot.wasm`, registered under `web.wasm32` in
`kas3.gdextension`). Because it omits the AS3 front end and Godot's embedded declaration tables, it loads
the precompiled `res://.kas3/program.kas3` binary IR module that `AS3IOSExport` packs automatically during
Godot's Web export. The extension itself is ~845 KiB raw / ~268 KiB Brotli. Pass `--compiler` to `tests/build_web.sh` to build
`bin/web/libkas3_godot_compiler.wasm` with the in-browser compiler and the `web_reload` hot-reload C API
(`kas3_web_reload`, `kas3_web_last_error`, `kas3_web_reset_sources`). Select that binary with
`web.wasm32 = "res://bin/web/libkas3_godot_compiler.wasm"` in the project descriptor.
[Calling the Web reload API](../../docs/hot-reload.md#editing-a-running-web-export)

Export a project with Godot 4.7's **Web** preset with `variant/extensions_support=true` and
`variant/thread_support=false`; scripts run on the interpreter in the browser without requiring
`SharedArrayBuffer` headers. To shrink Godot's own `index.side.wasm` template as well, use
`tools/build_web_template.sh --2d <godot checkout> <output.zip>`. Native ahead-of-time WebAssembly program
libraries are future work.

## The program library

A project's scripts, written as C++ by `kas3c cpp --godot` and built into one shared library, are the
project's program library. When the extension loads the scripts, it looks for one:

1. The file that `KAS3_PROGRAM_LIBRARY` names.
2. `bin/libkas3_program.dylib` in the project (`.so` on Linux).
3. On macOS, `libkas3_program.dylib` in the folder the extension library was loaded from. In an exported
   app, that is `Contents/Frameworks`.
4. A library the extension built itself, under `.godot/kas3`.

The library must have been built from the scripts as they are now, which the extension checks with a
fingerprint of the compiled module, and for this runtime's layout. If it was, the scripts run as native
code and Godot's output says so. If not, a warning says why and the interpreter runs the scripts.

To build one by hand, run this from the project's folder:

```sh
kas3c cpp --godot --unit --remember $(find . -name '*.as' -not -path '*/.*' -not -path './tests/*' | sed 's|^\./||' | LC_ALL=C sort) -o native/
c++ -std=c++17 -O2 -fno-exceptions -fno-rtti -ffp-contract=off -fno-unroll-loops -fvisibility=hidden \
    -I <repository>/compiler/runtime -I <repository>/compiler/vm -I <repository>/compiler/ir \
    -I <repository>/compiler/src -shared native/*.cpp -o bin/libkas3_program.dylib
```

Give the same files the extension reads, in sorted order: every `.as` file except those in folders whose
name starts with a dot, folders marked with `.gdignore`, and the project's test folders. Both must compile the same module. Leave
`--remember` out for a library you ship.

The flags for Linux are in `play_cache.h`. Debian GCC 12.2 built both the extension and the generated program library for headless Godot 4.7.2 on ARM64 Linux.

With a program library loaded, everything else in this folder works as before. The runtime's host keeps an
interpreter over the same module, in which each function's body is native code. A call from Godot runs the
generated function itself. See [runtime/README.md](../runtime/README.md).

Objects created as native code are updated in place by the reloads that follow, as the interpreter's own
are, when the library was written with `kas3c cpp --remember`. The library Play builds always is. In a debug
build the host then remembers each object's constructor arguments
([runtime/README.md](../runtime/README.md#what-objects-are-constructed-with)).

The time limit on a call from the engine (Error #1502) is the project's setting either way: the extension
hands it to the interpreter and to the host of a program library alike.

### Building on Play

With the project setting `actionscript/native/play` on, the extension builds the program library itself
when a game runs from its project folder. The setting is on by default on macOS, where the build has been
run, and off elsewhere.

- **The key.** A build is identified by the scripts as compiled, the runtime's layout, the backend and the
  runtime headers this extension carries, the C++ compiler, and the flags. If `.godot/kas3` has
  `libkas3_program_<key>`, the extension loads it. No compiler runs.
- **A build.** Without that library, the game starts on the interpreter and says so. The scripts are
  written as C++ on a thread, and the compiler runs beside the game at a lower priority. When it ends, the
  next run can load the finished library. If the game closes first, the compiler can finish independently.
- **An edit during Play.** Apply the source edit on the interpreter. Once its build is available and jobs
  and iterator cleanup have drained, verify the library against the running module and move the live
  state to its native host between calls. Each open worker receives an ordered handoff at the tail of
  its mailbox. Only the newest accepted edit can install a library. A build or load failure leaves the
  current source running. A source-debug session keeps the interpreter.
- **No path to this repository.** The extension carries the backend and the runtime's headers
  (`tools/embed_runtime.py`). The library is always built for the runtime that loads it, wherever the
  extension is installed.
- **The cache.** `.godot/kas3` holds, for each build, a folder `<key>/` with the C++ and `build.log`, the
  library, a `<key>.building` marker while it's built, and a `<key>.failed` marker if it couldn't be. A
  library is never overwritten. When a build begins, old builds are removed, except those in use and the
  three newest others.
- **No compiler.** One warning names what to install, and the interpreter runs the scripts. On macOS the
  extension looks for Xcode's command line tools itself and never runs `/usr/bin/c++` without them,
  because that would open an install window. `KAS3_CXX` names another compiler.
- **A failed build** is reported once, with the path of the compiler's output, and isn't tried again.
  Delete `.godot/kas3` to try again.
- **Nothing waits for the compiler.** `play_build` starts it and checks once a frame whether it has ended.
- **Where nothing is built:** in the editor, in a game run from a pack (an export, the iOS Simulator), on
  a system other than macOS and Linux, and in a project with a library given by hand. The Linux path is
  available with the setting enabled. Live replacement has been exercised in Godot on macOS and headless ARM64 Linux.

`play_cache.h` and `toolchain.h` include nothing from Godot, so `tests/test_play_cache.cpp` tests the rules
with folders of its own. `tests/play_godot.py` plays a project in Godot: twice, edited between runs, with
no compiler, and with a compiler that fails.

`KAS3_NATIVE_PLAY` overrides the project setting: `1` for on, `0` for off. The tests set it to `0` for
every run except those that test the build.

## Inspecting asynchronous work

Godot's Debugger → Monitors shows three custom monitors while the game runs. **Kumikae/Waiting Tasks** counts suspended async frames. **Kumikae/Timers** counts scheduled delays. **Kumikae/Running Jobs** counts dispatched `Task.run` requests on worker lanes. A task can wait on a timer or a worker job, so the counts can overlap.

To print the suspended frames, call `dump_waiting_tasks()` on the ActionScript language object. Each line contains the AS3 function, file, line of the await, and its dependency. For example, this GDScript prints the inventory on demand.

```gdscript
for index in Engine.get_script_language_count():
    var language := Engine.get_script_language(index)
    if language is AS3Language:
        language.dump_waiting_tasks()
```

A one-shot signal await registers the running async frame. The generated frame reserves a typed
field for its payload, and the scheduler tracks its source line in a compact list. Godot keeps
the ordinary listener order, including listeners written in other languages. A main-thread emit
reads Godot's arguments directly. A foreign-thread emit copies them into an inbox before waking
the owner. A signal stream with no explicit capacity keeps the entire backlog. With a positive capacity,
the inbox retains the newest emissions up to that limit before handing them to the VM. The GDExtension callable uses the registration address as its identity. A callable saved
by script keeps the record alive until that copy is released. Waiting records share a bounded set of
locks, and each emitter watches its listeners in a compact array. Hot reload rebinds a live wait to the compatible frame or disconnects it when
its suspension point changed.

### Godot calls from workers

`worker_engine.cpp` gives each worker a private host. The extension resolves the permitted singleton
objects on the main thread at startup. Both the checker and the host use `godot/worker_api.h`
for method names. The Godot 4.7.2 audit covered the clock and CPU count, geometry functions and
local Base64 buffers in `core/os/time.cpp`, `core/math/` and `core/core_bind.cpp`. The cache query goes
through the lock in `ResourceCache::has`. File and directory existence checks open their own accessors.
The compiler reports unsupported resource constructors and typed resource or packed-array members at their AS3 source locations. The isolated host also checks runtime argument values such as the image format.
The pathfinding methods in `core/math/a_star.cpp` operate on a worker-created graph.

`ResourceSaver` can run custom saver or editor filesystem callbacks, and `ArrayMesh` construction and
surface changes call the rendering server. Those operations stay on the owning thread. Pass packed
vertex and index arrays back to the caller when building a mesh. The [triangle example](../tests/godot_project/WorkerMesh.as)
builds its vertices in a job, awaits them on the owner and saves the resulting mesh as a Godot resource.

### Godot's worker pool

On native Godot builds, `Task.run` uses the engine's `WorkerThreadPool`. `Task.workers` reports Kumikae's lane budget, bounded by the engine pool size and its `threading/worker_pool/low_priority_thread_ratio`. Other engine work shares this budget. A setting of zero uses the cooperative fallback. `Parallel.each` schedules a high-priority native group with its own pool budget and joins it before returning. Its index writes are visible immediately after the call. Persistent `Worker` handlers keep their own native threads.

### Source debugging

The desktop extension installs a statement hook on the project interpreter when Godot's debugger is
active and the game opted in. `source_debugger.cpp` calls `EngineDebugger::script_debug`, so the
local console and remote editor use Godot’s existing debugger transport. The language extension
reads the stopped VM's frames synchronously. A pending step retains the current async activation
across suspension. For a sequence or stream, it retains the producer so later pulls remain
identifiable even when a stream creates a fresh task for each read. The resumed activation can
have a different VM stack depth and different callers.

The game thread copies enabled breakpoint locations from Godot into per-generation atomic flags.
An opted-in mailbox or job interpreter checks those flags on its execution thread. At a stop the
game thread borrows the parked VM to copy stack locations, locals and members. It releases the
queue lock before presenting those values to Godot. A cancelled worker can exit while the editor
still holds its snapshot. A worker’s step applies to the request that received the command, even
when a later job reuses the same pooled interpreter. The editor uses its usual game-thread debug
session and shows the execution thread ID in Globals.

Rider's managed debugger adds `--kas3-inspect` to the game's user arguments at launch. At a
breakpoint the extension then signals that it can accept live inspection requests.
Godot's own editor continues to receive its standard breakpoint and stack messages.
The extension resolves an AS3 field, an indexed element or a Godot property when the user expands it.
A stop identifier ties each request to the paused invocation. Resuming invalidates its handles.
A watch can call read-only native queries such as `getChildCount()` and `getParent()`. The IDE
runs scalar expressions through the host compiler. Only **Set Value** writes to the paused game.

Debug-library lowering preserves source locals in typed task frame fields, including values that
production liveness analysis discards. Debug runs bypass the native Play cache and its background
build. [Launch and inspect a scene](../../docs/godot.md#debug-as3-on-desktop).

A script reload carries open worker mailboxes to the new interpreter. Godot checks their handler and
callbacks before committing the edit. A mailbox running generated code holds the loaded program
library until earlier messages finish and the replacement executor takes over. When desktop Play
installs the edited library, eligible handlers switch back to generated code at the next mailbox handoff.

A mobile debug preset with the `kas3_source_debug` feature saves the same debug-library IR in
`res://.kas3/debug.kas3`. Its dedicated mobile library is built with `KAS3_RUNTIME_ONLY=ON`
and `KAS3_MOBILE_SOURCE_DEBUGGER=ON`. It loads that module from the pack and installs the hook
only when the debug engine has an active debugger. The regular mobile library and release
pack use the ordinary execution path. [Mobile debugging](../../docs/godot.md#debug-a-mobile-export).

The dedicated Web debug extension enables `KAS3_WEB_SOURCE_DEBUGGER`. The export plugin packs debugger kernels only for a debug Web preset with `kas3_source_debug` and a program that opens a worker. Each worker gets a separate control port. The owner forwards stopped snapshots and commands asynchronously over Godot’s `kas3_web` message capture. Worker IDs identify the lane, request IDs identify messages, and stop IDs prevent an editor from resuming an old pause. The editor sends initial breakpoints before the first handler runs. Loss of the remote session releases pending stops. [Debug Web workers](../../docs/godot.md#debug-web-workers).
