package app.anicanon.kumikae.as3.panel

import app.anicanon.kumikae.as3.run.GodotRunConfiguration
import app.anicanon.kumikae.as3.run.KumikaeRunType
import app.anicanon.kumikae.as3.run.WebRunConfiguration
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
    private data class Stop(val line: Int, val breakpoint: Boolean = false)

    fun run(project: Project, root: VirtualFile, port: String, report: Path) {
        val web = System.getenv("KUMIKAE_WEB_DEBUG_PROBE") == "1"
        val source = checkNotNull(root.findChild(if (web) "DebugMail.as" else "DebugProbe.as"))
        val lines = Files.readAllLines(source.toNioPath())
        val debugger = XDebuggerManager.getInstance(project)
        fun line(part: String) = lines.indexOfFirst { part in it }.also { check(it >= 0) { "Missing $part" } }
        val worker = System.getenv("KUMIKAE_WORKER_DEBUG_PROBE") == "1"
        val stops = if (web) {
            val first = line("saved = bump(saved);")
            listOf(Stop(first, breakpoint = true), Stop(first + 1))
        } else if (worker) {
            listOf("saved += calls;", "saved += value;").flatMap {
                val first = line(it)
                listOf(Stop(first, breakpoint = true), Stop(first + 1))
            }
        } else {
            listOf(
                Stop(line("marker += 1;"), breakpoint = true),
                Stop(line("await Task.delay")),
                Stop(line("trace(\"finished")),
            )
        }
        UiProbeDispatch.edt {
            val type = XBreakpointType.EXTENSION_POINT_NAME.extensionList.single { it.id == "kumikae-as3-line" }
                as XLineBreakpointType<*>
            ApplicationManager.getApplication().runWriteAction {
                for (stop in stops.filter { it.breakpoint }) {
                    check(type.canPutAt(source, stop.line, project))
                    debugger.breakpointManager.addLineBreakpoint(type, source.url, stop.line, null)
                }
            }
            val manager = RunManager.getInstance(project)
            val settings = manager.createConfiguration(
                "AS3 debugger probe",
                KumikaeRunType.factory(if (web) KumikaeRunType.Kind.WEB else KumikaeRunType.Kind.GAME),
            )
            if (web) {
                (settings.configuration as WebRunConfiguration).options.preset = "Web"
            } else {
                (settings.configuration as GodotRunConfiguration).options.debugPort = port
            }
            val env = ExecutionEnvironmentBuilder.create(
                DefaultDebugExecutor.getDebugExecutorInstance(),
                settings,
            ).build()
            env.runner.execute(env)
        }
        val observed = mutableListOf<String>()
        try {
            for ((index, expected) in stops.withIndex()) {
                UiProbeDispatch.await("AS3 debugger at line ${expected.line + 1}") {
                    val session = debugger.currentSession
                    val location = session?.currentStackFrame?.sourcePosition
                    session?.isSuspended == true && location?.file == source && location.line == expected.line
                }
                val frame = checkNotNull(debugger.currentSession?.currentStackFrame)
                val scopes = UiProbeDebuggerVariables.children(frame)
                val locals = scopes.entries.firstOrNull { it.key.equals("locals", ignoreCase = true) }
                val variables = locals?.let { UiProbeDebuggerVariables.children(it.value) } ?: scopes
                val argument = if (web || worker) "value" else "id"
                check("saved" in variables && argument in variables) { "Missing locals in ${variables.keys}" }
                observed += "${source.name}:${expected.line + 1} locals=${variables.keys}"
                Files.write(report.resolve("debugger-stops.txt"), observed)
                val next = stops.getOrNull(index + 1) ?: break
                UiProbeDispatch.edt {
                    val session = checkNotNull(debugger.currentSession)
                    if (next.breakpoint) session.resume() else session.stepOver(false)
                }
            }
        } finally {
            UiProbeDispatch.edt { debugger.currentSession?.stop() }
        }
    }
}
