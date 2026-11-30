<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="editors/jetbrains/src/main/resources/META-INF/pluginIcon_dark.svg">
    <img src="editors/jetbrains/src/main/resources/META-INF/pluginIcon.svg" alt="Kumikae AS3" width="96" height="96">
  </picture>
</p>

# Kumikae AS3

ActionScript 3 as a first-class scripting language for Godot 4, by [AniCanon](https://github.com/AniCanon).

You write AS3 classes that extend Godot's own classes and attach them to nodes, as you do with GDScript or
C#. While you work, an interpreter runs your scripts and reloads them when you save. For speed, the same
scripts compile to native code through C++.

> **Status: alpha.** Scripts run in Godot 4.7 on macOS and in the iOS Simulator, with hot reload and editor
> support in Rider and VS Code. Native code is level with or ahead of Godot C# on the project's ten macOS frame
> benchmarks, and Godot builds it when you press Play on macOS or export for iOS and Android. Signed Android builds run on ARM64 hardware and the emulator.
> Godot’s desktop debugger follows AS3 across `await` and `yield`. Godot and Rider can also step through a Web worker while the game keeps running.
> Headless Godot on ARM64 Linux can build native scripts and replace them while the game runs. Windows and Linux Godot exports are pending. See the
> [roadmap](docs/roadmap.md).

## What a script looks like

```actionscript
package game {
    import godot.*;

    public class Player extends CharacterBody2D {
        [Export] public var speed:Number = 300;
        [Export] public var jumpSpeed:Number = 400;
        [Export] public var hitbox:Area2D;
        [Signal] public var died:Signal;

        override public function _ready():void {
            hitbox.bodyEntered.add(onBodyEntered);
        }

        override public function _physicsProcess(delta:Number):void {
            velocity.x = Input.getAxis("left", "right") * speed;
            if (isOnFloor() && Input.isActionJustPressed("jump")) {
                velocity.y = -jumpSpeed;
            }
            moveAndSlide();
        }

        private function onBodyEntered(body:Node2D):void {
            if (body.isInGroup("enemies")) {
                died.emit();
                queueFree();
            }
        }
    }
}
```

- **The class extends a Godot class.** Attach the script to a `CharacterBody2D` node and Godot calls
  `_ready` and `_physicsProcess`.
- **`[Export]` shows a field in the inspector,** including fields typed as Godot nodes, resources, or your
  own `Node` and `Resource` script classes, and `[Signal]` declares a signal other scripts can listen to.
  Both are ordinary AS3 metadata tags.
- **Godot's API reads as AS3.** Methods are lowerCamel (`moveAndSlide`), Godot's properties are AS3
  properties (`velocity`), and a signal is a property you add a listener to (`bodyEntered.add`).
- **`velocity.x = ...` changes the body's velocity.** The compiler writes the changed vector back.
- **Mistakes are compile errors.** A misspelled method or a wrong argument type is reported with its file,
  line and column before the game runs.

## What you get

| | |
|---|---|
| **The whole Godot API, typed** | All 1,036 Godot classes are available under AS3 names and checked at compile time, including arithmetic on `Vector2` and the other math types. |
| **The AS3 language** | Classes, interfaces, closures, `Array`, `Vector.<T>`, `Dictionary`, `try`/`catch`, `RegExp`, `Date`, `JSON`, and AS3's runtime errors with stack traces. |
| **Async and background work** | Await signals and iterate typed streams in AS3. Run CPU work on desktop, mobile and Web using one-off jobs or a persistent worker with a typed `onMessage` handler. [Async syntax](docs/language.md#async-functions-and-streams) · [Workers and parallel loops](docs/standard-library.md#concurrency). |
| **Hot reload** | Save a script while the game runs and the game takes the new code and keeps its state. On desktop and in the iOS Simulator. [How it works](docs/hot-reload.md). |
| **Native speed** | The same scripts compile to native code, level with or ahead of Godot C# on the ten macOS frame benchmarks. [The numbers and the techniques](docs/performance.md). |
| **Editor support** | Syntax highlighting and completion in [Godot's Script editor](docs/godot.md#edit-scripts-in-godot). [Rider](editors/jetbrains/README.md) and [VS Code](editors/vscode/README.md) also use the language server for live errors, navigation and hover. Rider adds run configurations, scene editors, device panels and a test runner. |
| **Claude Code** | A [standalone plugin](editors/claude/README.md) uses the compiler’s language server and builds, runs and tests a game on desktop, Web, iOS Simulator and Android emulator. |
| **Tests in AS3** | A small [testing library](testing/README.md) with results shown in Rider. |

## Get started

To run your first desktop game on an Apple silicon Mac, open Rider or IntelliJ IDEA.
The Kumikae AS3 plugin includes the AS3 compiler and Godot extension.

1. [Install Kumikae AS3 from JetBrains Marketplace](https://plugins.jetbrains.com/plugin/36313-kumikae-as3)
   and restart the IDE. In IntelliJ IDEA, also install **LSP4IJ** for AS3 language support.
   If the Marketplace release is pending, see [Install from disk](editors/jetbrains/README.md#install-the-plugin).
2. Choose **File → New Project → Kumikae AS3 Game** and name your game. Under **Game engine**, the wizard finds
   Godot 4.7 automatically. If needed, choose **Install Godot 4.7.2** or **Choose existing…**, then click **Create**.
   In plugin 0.2.5, install Godot 4.7 separately before you press **Run**.
   The wizard creates a playable scene, starter scripts, and a **Game** run configuration.
3. Select **Game** and press **Run**. Edit a script and save it to see the change in the running game.

For mobile targets, see [Run on iOS or Android](editors/jetbrains/README.md#run-on-ios-or-android).
To build the compiler yourself or use the command line, see the [compiler guide](compiler/README.md#build-and-test).

## How it works

![How an .as file becomes a running game](docs/diagrams/pipeline.svg)

1. **The front end** reads your `.as` files, resolves names and checks types against Godot's API.
2. **The typed IR** (intermediate representation) is the single definition of what your program means.
3. **The interpreter** runs the IR directly. You need no C++ toolchain while you work, and you get hot
   reload.
4. **The C++ backend** writes the IR as C++, and the platform's own compiler turns that into native code.
   There is no just-in-time compiler, because iOS and consoles forbid one.

Both ways of running a program must behave identically: one suite of AS3 programs runs on both, and a
difference is a failing test. Read more in [How it works](docs/how-it-works.md).

## Progress

| Area | State |
|---|---|
| Compiler front end: parser, names, types, Godot's API | Built |
| Language server: errors, completion, navigation, hover | Built |
| Interpreter in Godot: the AS3 language, `[Export]`, `[Signal]`, hot reload | Built |
| Native code through C++ | Built; level with or ahead of C# on the frame benchmarks |
| Native code when you press Play | Built; on by default on macOS |
| iOS | Native AS3 runs in the Simulator and on a physical iPhone. [iOS export and signing](docs/godot.md#ios) |
| Rider plugin and VS Code client | Syntax highlighting and completion |
| Debugger | Desktop AS3 breakpoints and stepping across `await` and `yield`. Rider’s **Debug** action launches the selected desktop or mobile game with AS3 breakpoints. Web exports support per-worker breakpoints, stepping and locals in Godot and Rider. [Desktop setup](docs/godot.md#debug-as3-on-desktop) · [Web setup](docs/godot.md#debug-web-workers) |
| Android ARM64 | Debug and native release games run on an ARM64 emulator |
| ARM64 Linux | Native Play and worker debugging verified in headless Godot 4.7.2. [Build and test details](compiler/tests/README.md#tests-inside-godot) |
| Windows | Planned |
| Consoles | Planned, in a separate repository |

The [roadmap](docs/roadmap.md) has the detail and the known limits.

## Repository layout

| Path | Contents |
|---|---|
| [`compiler/`](compiler/README.md) | The compiler, the interpreter, the C++ backend, the Godot extension and the language server, with their tests. |
| [`editors/`](editors/README.md) | The Rider plugin and the VS Code client. |
| [`testing/`](testing/README.md) | The AS3 testing library and its runner. |
| [`examples/`](examples/coin-dash/README.md) | Coin Dash, a playable 30-second rooftop score attack written in ActionScript 3. |
| [`docs/`](docs/README.md) | The language, using AS3 in Godot, how it works, performance, hot reload and the roadmap. |

To change the code, start with [CONTRIBUTING.md](CONTRIBUTING.md).

## License and credits

AniCanon licenses Kumikae AS3 under the [MIT License](LICENSE). You can ship a commercial game and
keep its source private. When you distribute the Kumikae runtime with your game, include a copy of
the license and its copyright notice.

The JetBrains plugin’s light and dark AS3 file icons are adapted from the
[ActionScript icon in vscode-icons](https://github.com/vscode-icons/vscode-icons/blob/master/icons/file_type_actionscript.svg)
by Roberto Huertas and the vscode-icons contributors. Both variants use
[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). The
[icon notice](editors/jetbrains/src/main/resources/icons/NOTICE.md) describes the changes.

The generated Godot API declarations carry [Godot’s MIT notice](compiler/godot/NOTICE.md).
