package app.anicanon.kumikae.as3.run

import com.intellij.execution.configurations.GeneralCommandLine
import org.junit.jupiter.api.Test
import java.nio.file.Path
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class MobileDebugLaunchTest {
    private val project = Path.of("/games/Coin Dash")
    private val native = Path.of("/Kumikae AS3/native")
    private val godot = Path.of("/Godot Tools/Godot")

    @Test fun `the adapter keeps the selected launcher arguments and its Android SDK environment`() {
        val launch = GeneralCommandLine(
            "python3",
            "-I",
            "-u",
            native.resolve("tools/android_run.py").toString(),
            project.toString(),
            "Android QA",
            "emulator-5556",
        ).withEnvironment("JAVA_HOME", "/Rider IDE/jbr")
        val wrapped = mobileDebugCommand(project, native, godot, launch)
        val arguments = wrapped.getCommandLineList(null)
        assertEquals(
            listOf(
                "python3",
                "-I",
                "-u",
                native.resolve("tools/mobile_debug_adapter.py").toString(),
                "--project",
                project.toString(),
                "--godot",
                godot.toString(),
            ),
            arguments.takeWhile { it != "--" },
        )
        assertEquals(launch.getCommandLineList(null), arguments.drop(arguments.indexOf("--") + 1))
        assertEquals("/Rider IDE/jbr", wrapped.environment["JAVA_HOME"])
        assertEquals(project.toFile(), wrapped.workDirectory)
    }

    @Test fun `only debugging a physical iPhone requests a network listener`() {
        val launch = GeneralCommandLine("/usr/bin/python3", "-I", "-u", "ios-device.py")
        val simulator = mobileDebugCommand(project, native, godot, launch)
        val physical = mobileDebugCommand(project, native, godot, launch, deviceNetwork = true)
        assertFalse("--device-network" in simulator.parametersList.list)
        assertTrue("--device-network" in physical.parametersList.list.takeWhile { it != "--" })
    }
}
