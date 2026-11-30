package app.anicanon.kumikae.as3.panel

import app.anicanon.kumikae.as3.run.GodotRunConfiguration
import app.anicanon.kumikae.as3.run.KumikaeRunType
import com.intellij.execution.RunManager
import com.intellij.execution.executors.DefaultDebugExecutor
import com.intellij.execution.runners.ExecutionEnvironmentBuilder
import com.intellij.openapi.application.ApplicationManager
import com.intellij.openapi.project.Project
import com.intellij.openapi.vfs.VirtualFile
import com.intellij.xdebugger.XDebuggerManager
import com.intellij.xdebugger.breakpoints.XBreakpointType
import com.intellij.xdebugger.breakpoints.XLineBreakpointType
import java.nio.file.Files
import java.nio.file.Path

/** Drives the desktop Game configuration and a real Godot editor through the IDE's debugger. */
internal object UiProbeDebugger {
    fun run(project: Project, root: VirtualFile, port: String, report: Path) {
        val source = checkNotNull(root.findChild("DebugProbe.as"))
        val lines = Files.readAllLines(source.toNioPath())
        val debugger = XDebuggerManager.getInstance(project)
        val stops = listOf("marker += 1;", "await Task.delay", "trace(\"finished").map { part ->
            lines.indexOfFirst { part in it }.also { check(it >= 0) }
        }
        UiProbeDispatch.edt {
            val type = XBreakpointType.EXTENSION_POINT_NAME.extensionList.single { it.id == "kumikae-as3-line" }
                as XLineBreakpointType<*>
            check(type.canPutAt(source, stops.first(), project))
            ApplicationManager.getApplication().runWriteAction {
                debugger.breakpointManager.addLineBreakpoint(type, source.url, stops.first(), null)
            }
            val manager = RunManager.getInstance(project)
            val settings = manager.createConfiguration(
                "AS3 debugger probe",
                KumikaeRunType.factory(KumikaeRunType.Kind.GAME),
            )
            (settings.configuration as GodotRunConfiguration).options.debugPort = port
            val env = ExecutionEnvironmentBuilder.create(
                DefaultDebugExecutor.getDebugExecutorInstance(),
                settings,
            ).build()
            env.runner.execute(env)
        }
        val observed = mutableListOf<String>()
        try {
            for ((index, expected) in stops.withIndex()) {
                UiProbeDispatch.await("AS3 debugger at line ${expected + 1}") {
                    val session = debugger.currentSession
                    val location = session?.currentStackFrame?.sourcePosition
                    session?.isSuspended == true && location?.file == source && location.line == expected
                }
                val frame = checkNotNull(debugger.currentSession?.currentStackFrame)
                val scopes = UiProbeDebuggerVariables.children(frame)
                val locals = scopes.entries.firstOrNull { it.key.equals("locals", ignoreCase = true) }
                val variables = locals?.let { UiProbeDebuggerVariables.children(it.value) } ?: scopes
                check("saved" in variables && "id" in variables) { "Missing locals in ${variables.keys}" }
                observed += "${source.name}:${expected + 1} locals=${variables.keys}"
                Files.write(report.resolve("debugger-stops.txt"), observed)
                if (index <
                    stops.lastIndex
                ) {
                    UiProbeDispatch.edt { checkNotNull(debugger.currentSession).stepOver(false) }
                }
            }
        } finally {
            UiProbeDispatch.edt { debugger.currentSession?.stop() }
        }
    }
}
