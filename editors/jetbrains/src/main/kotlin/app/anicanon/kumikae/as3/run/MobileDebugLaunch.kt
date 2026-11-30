package app.anicanon.kumikae.as3.run

import com.intellij.execution.configurations.GeneralCommandLine
import java.nio.file.Path

/** The IDE talks DAP over stdio. The adapter starts the selected game's launcher after breakpoints arrive. */
internal fun mobileDebugCommand(
    project: Path,
    native: Path,
    godot: Path,
    launch: GeneralCommandLine,
    deviceNetwork: Boolean = false,
): GeneralCommandLine {
    val adapter = native.resolve("tools/mobile_debug_adapter.py")
    val command = GeneralCommandLine(
        launch.exePath,
        "-I",
        "-u",
        adapter.toString(),
        "--project",
        project.toString(),
        "--godot",
        godot.toString(),
    )
    if (deviceNetwork) command.addParameter("--device-network")
    command.addParameter("--")
    command.addParameters(launch.getCommandLineList(null))
    return command.withWorkDirectory(project.toFile()).withEnvironment(launch.environment)
}
