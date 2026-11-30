# Hot reload

When you save a script while the game runs, the game takes the new code and keeps its state. You don't
restart the game or the scene. This page explains what a reload does, what it can't do, and why.

Hot reload works when you run a project from its folder in a debug build, on desktop and in the iOS
Simulator. An exported game doesn't watch its scripts.

![What happens when you save a script](diagrams/hot-reload.svg)

A live `Function` or typed callback keeps its receiver and captured variables. Its target follows the
method or function name if code moves within the module. Several anonymous functions in one scope
can share a name. Reload can move one of those when its AS3 body uniquely identifies it in
both builds. A changed capture layout or an ambiguous target can require restarting the scene.
Giving the function expression a distinct name makes its target identifiable across body edits.

## What happens when you save

The extension checks the project's `.as` files five times a second. When one changes:

1. **Every script is compiled again,** as one program.
2. **If there's an error, nothing changes.** Godot prints the errors and the game carries on with the code
   it had.
3. **If the scripts compile, every live object moves onto the new code.** A field that kept its name and
   kind keeps its value. Static fields keep theirs. Listeners added before keep listening, and run the new
   code.
4. **Constants take their new values.**
5. **Objects built from old values are updated in place,** where that is provably safe. The next section
   explains the rule.
6. **Godot prints one line** that says what was updated and what wasn't.

```text
ActionScript: reloaded 12 scripts.
ActionScript: objects updated in place: Coin. Not updated: Hud (it extends Godot's Control).
Restart the scene to see the new code on those.
```

## Returning to native code during desktop Play

When Play builds the project's native library, a saved edit takes effect on the interpreter while the
game continues. The C++ compiler runs in the background. Only the latest accepted source can replace
the interpreter. Godot installs its matching library between script calls, after outstanding jobs and
iterator cleanup finish. A continuously busy job pool can delay the switch.

The switch keeps live instances, statics, suspended calls, and signal listeners. Each open worker
switches between mailbox requests, keeps its handler fields and request IDs, and delivers accepted
replies in order. Eligible handlers use generated code. Godot prints
`ActionScript: the edited scripts run as native code.` once the owner has switched.
A failed build or unusable library leaves the edit running on the interpreter.

Desktop Play builds by default on macOS. On ARM64 Linux, enable `actionscript/native/play` or set `KAS3_NATIVE_PLAY=1`. GCC 12.2 and headless Godot 4.7.2 passed the native reload and worker debugger checks. A source-debug session
uses the interpreter. Packed exports and projects using a manually supplied program library need
another build to run edited source as native code. [Native Play settings](godot.md#native-code)

## Updating objects in place

New code alone doesn't change an object that already exists. Suppose a constant sets the size of a coin:

```actionscript
// Rules.as
package {
    public class Rules {
        public static const COIN_WIDTH:Number = 24;
    }
}
```

```actionscript
// Coin.as
package {
    public class Coin {
        public var x:Number;
        public var y:Number;
        public var width:Number;

        public function Coin(x:Number, y:Number) {
            this.x = x;
            this.y = y;
            width = Rules.COIN_WIDTH;
        }
    }
}
```

You change `COIN_WIDTH` to 32 and save. The coins on screen were built with 24, and nothing in the new
code would change that. So the reload does what the constructor would do now:

1. For each live `Coin`, it runs the new constructor on a throwaway object, with the arguments the coin was
   built with.
2. It compares the throwaway's fields with the values the coin's constructor gave it originally.
3. A field whose first value changed, and that still holds the old first value, takes the new one.
4. A field the game has changed since is left alone.

Every coin on screen gets the new width. A coin that a magnet has moved stays where the magnet put it. A
second edit starts from what the first one gave.

### When an object is updated

Running a constructor twice is only safe if it has no effect beyond the object it builds. The compiler
proves that for each class, and refuses whatever it can't prove.

| Updated in place | Not updated, and named in the log with the reason |
|---|---|
| A plain AS3 class whose constructors depend only on their arguments and on constants | A class that extends a Godot class. A node's set-up can't be run again on a throwaway. |
| The constructor may compute numbers, Booleans and text, set the object's own fields, and call its own methods that do the same | A constructor that reads or writes a static variable, creates an object, calls Godot, reads the clock or a random number, or prints |
| | An object built with an argument that is an object or a Godot value |

An object that isn't updated behaves as before: a new field starts empty, and a new first value shows on
objects created afterward.

### Restarting when you want to

A reload never restarts the scene on its own. When you want the new code on everything, restart the scene.
The AS3 script language object that the extension registers with Godot has a `restart_scene()` method for
this, which a tool or a GDScript helper can call. It starts the running scene again from its file and says
what that doesn't rebuild, such as nodes outside the scene. A scene whose own `.tscn` file you edited does restart by itself.

## What it costs

To rerun a constructor, the game remembers the arguments each object was built with. It does that only in
a debug build inside Godot, including a native iOS debug export. Release builds omit this bookkeeping.

| Creating and dropping objects, and nothing else | Cost of remembering |
|---|---|
| On the interpreter | About 2.5% |
| On the interpreter, for a class whose constructor can't be rerun, where the first values are kept too | 7% to 9% |
| In native code, two million objects with a text field | 10% more instructions |
| In native code, a frame that creates 20,000 objects of four numbers | 27% more instructions |

Native code pays more in proportion because it does so little else to create an object. A game whose
frames aren't made of object creation sees none of it. A library built with `--remember` that runs where
nothing is remembered, such as an exported game, tests one flag for each object it creates, which costs
about 3% on the same two programs.

## Waiting functions and workers

Unedited async functions keep their wait and resume in the new program. The runtime rebinds signal
listeners, timers and groups. If an edit changes a waiting function, its awaiter receives `Cancelled`
and the log names the old function. A sequence or stream whose producer changed ends. A pending
stream read receives `Cancelled`. An unchanged producer keeps its current position.

An accepted source edit cancels outstanding `Task.run` jobs after validating the live instances,
statics, listeners and mailboxes. A rejected edit lets those jobs finish on their original code.
The later switch to native code waits for jobs started on the edited source to finish. A persistent `Worker` keeps its handle, request IDs and FIFO
mailbox. Messages posted before the edit finish on the old handler. Between messages, the worker
moves its live handler fields onto the edited class. The next request runs the new `onMessage`.
A long-running handler can finish on its own thread while the game continues.

Pending successes and failures reach the edited reply and error callbacks in posting order, including
replies from a worker that is closing. Existing DTO fields follow their names across an edit. Aliases,
cycles and shared `AtomicInt` cells survive. Newly added fields start with their empty values.

The game keeps its current program if an open worker loses its checked construction site, its message
signature changes, or the runtime cannot rebind its callbacks. If only the worker's private state
reaches a removed class, each new request receives an error callback naming that class. The worker
keeps its last usable state so a later edit that restores the class can resume processing. On Web,
hot reload requires the build that includes the compiler.

### Editing a running Web export

Build the Web extension with `compiler/tests/build_web.sh --compiler <godot-cpp>` and select
`res://bin/web/libkas3_godot_compiler.wasm` for `web.wasm32` in the project's `.gdextension` file.
After the game starts, its page can call `kas3_web_reload(path, source)` with the exported script's
`res://` path and its replacement AS3 source. Both arguments are pointers to null-terminated UTF-8
strings in the game's Wasm memory. The call returns 1 for an accepted edit. On failure it returns
0 and `kas3_web_last_error()` gives a pointer to the diagnostic. The previous program and live
workers continue. `kas3_web_reset_sources()` restores the sources packed with the game.

In Godot 4.7's stock HTML shell, find the extension in `engine.rtenv.LDSO.loadedLibsByName` and call
its `exports.kas3_web_reload`. Allocate and free the two strings using the same runtime. The browser
test includes a complete JavaScript caller. [Web source reload example](../compiler/tests/test_web_game_reload.py)

## Limits

- **Native code keeps the arguments, not the first values.** An object created as native code by a
  constructor that couldn't be rerun at the time isn't updated, even after an edit makes the constructor
  rerunnable. The interpreter updates such an object. The log names the class and says why.
- **A program library you build by hand remembers nothing** unless you pass `--remember` to `kas3c cpp`.
- **A real phone can't see the folder you edit.** Reload works in the iOS Simulator, which shares your
  disk. Sending edits to a device is planned.
- **Removing a class that still has live objects stops the reload.** Godot tells you to restart.
- **Static variables keep the values the game gave them.** Restart the game to see a new first value.

## How this compares

The split between reload and restart follows Flutter: a hot reload keeps state, and a hot restart rebuilds
it.
