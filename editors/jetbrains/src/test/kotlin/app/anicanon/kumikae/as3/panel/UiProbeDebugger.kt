package app.anicanon.kumikae.as3.panel

import app.anicanon.kumikae.as3.run.AndroidRunConfiguration
import app.anicanon.kumikae.as3.run.GodotRunConfiguration
import app.anicanon.kumikae.as3.run.KumikaeRunType
import app.anicanon.kumikae.as3.run.SimulatorRunConfiguration
import app.anicanon.kumikae.as3.run.WebRunConfiguration
import com.intellij.execution.ExecutionTarget
import com.intellij.execution.ExecutionTargetManager
import com.intellij.execution.RunManager
import com.intellij.execution.executors.DefaultDebugExecutor
import com.intellij.execution.impl.ConsoleViewImpl
import com.intellij.execution.runners.ExecutionEnvironmentBuilder
import com.intellij.execution.ui.RunContentManager
import com.intellij.openapi.application.ApplicationManager
import com.intellij.openapi.project.Project
import com.intellij.openapi.vfs.VirtualFile
import com.intellij.xdebugger.XDebuggerManager
import com.intellij.xdebugger.breakpoints.XBreakpointType
import com.intellij.xdebugger.breakpoints.XLineBreakpointType
import java.nio.file.Files
import java.nio.file.Path

/** Runs the selected configuration through the IDE's debugger and inspects each stopped AS3 frame. */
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
        val mobile = System.getenv("KUMIKAE_MOBILE_DEBUG_PROBE")
        val kind = when {
            mobile == "iOS" -> KumikaeRunType.Kind.SIMULATOR
            mobile == "Android" -> KumikaeRunType.Kind.ANDROID
            web -> KumikaeRunType.Kind.WEB
            else -> KumikaeRunType.Kind.GAME
        }
        val manager = RunManager.getInstance(project)
        val settings = manager.createConfiguration("AS3 debugger probe", KumikaeRunType.factory(kind))
        var target: ExecutionTarget? = null
        if (mobile != null) {
            val id = Files.readString(root.toNioPath().parent.resolve("owned-device")).trim()
            val prefix = when {
                mobile == "Android" -> "kumikae.android."
                System.getenv("KUMIKAE_IOS_PHYSICAL_PROBE") == "1" -> "kumikae.ios.physical."
                else -> "kumikae.ios."
            }
            UiProbeDispatch.await("owned $mobile destination") {
                target = ExecutionTargetManager.getTargetsToChooseFor(project, settings.configuration)
                    .singleOrNull { it.id == prefix + id }
                target != null
            }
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
            when (val profile = settings.configuration) {
                is WebRunConfiguration -> profile.options.preset = "Web"
                is SimulatorRunConfiguration -> profile.options.preset = "iOS"
                is AndroidRunConfiguration -> profile.options.preset = "Android"
                is GodotRunConfiguration -> profile.options.debugPort = port
            }
            val builder = ExecutionEnvironmentBuilder.create(DefaultDebugExecutor.getDebugExecutorInstance(), settings)
            val env = target?.let { builder.target(it).build() } ?: builder.build()
            env.runner.execute(env)
        }
        val stopTimeout = if (mobile != null) 180L else 30L
        val observed = mutableListOf<String>()
        try {
            for ((index, expected) in stops.withIndex()) {
                UiProbeDispatch.await("AS3 debugger at line ${expected.line + 1}", state = {
                    val descriptor = RunContentManager.getInstance(project).allDescriptors.lastOrNull()
                    val console = descriptor?.executionConsole as? ConsoleViewImpl
                    val output = console?.editor?.document?.text.orEmpty()
                    Files.writeString(report.resolve("debugger-console.txt"), output)
                    "session=${debugger.currentSession?.sessionName}, exit=${descriptor?.processHandler?.exitCode}, " +
                        "console=${output.takeLast(2000)}"
                }, seconds = stopTimeout) {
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
                if (System.getenv("KUMIKAE_INSPECTION_PROBE") == "1") {
                    observed += UiProbeDebuggerInspection.verify(checkNotNull(debugger.currentSession), frame, index)
                }
                Files.write(report.resolve("debugger-stops.txt"), observed)
                val next = stops.getOrNull(index + 1) ?: break
                UiProbeDispatch.edt {
                    val session = checkNotNull(debugger.currentSession)
                    if (next.breakpoint) session.resume() else session.stepOver(false)
                }
            }
            if (mobile != null || (!web && port.isBlank())) {
                UiProbeDispatch.edt { checkNotNull(debugger.currentSession).resume() }
                UiProbeDispatch.await("AS3 debugger to resume") { debugger.currentSession?.isSuspended != true }
            }
        } finally {
            val session = debugger.currentSession
            UiProbeDispatch.edt { session?.stop() }
            if (session != null) {
                UiProbeDispatch.await("debugger process to stop") {
                    session.debugProcess.processHandler.isProcessTerminated
                }
            }
        }
    }
}
