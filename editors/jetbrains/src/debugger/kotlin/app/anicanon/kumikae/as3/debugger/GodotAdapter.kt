package app.anicanon.kumikae.as3.debugger

import app.anicanon.kumikae.as3.run.AndroidRunConfiguration
import app.anicanon.kumikae.as3.run.GodotLaunch
import app.anicanon.kumikae.as3.run.GodotRunConfiguration
import app.anicanon.kumikae.as3.run.SimulatorRunConfiguration
import app.anicanon.kumikae.as3.run.WebRunConfiguration
import com.intellij.execution.ExecutionException
import com.intellij.execution.ExecutionResult
import com.intellij.execution.configurations.RunProfile
import com.intellij.execution.executors.DefaultDebugExecutor
import com.intellij.execution.runners.ExecutionEnvironment
import com.intellij.openapi.project.Project
import com.intellij.platform.dap.DapBreakpointsDescription
import com.intellij.platform.dap.DapLaunchArgumentsProvider
import com.intellij.platform.dap.DapStartRequest
import com.intellij.platform.dap.DebugAdapterDescriptor
import com.intellij.platform.dap.DebugAdapterId
import com.intellij.platform.dap.DebugAdapterSupportProvider
import com.intellij.platform.dap.LaunchRequestArguments
import com.intellij.platform.dap.connection.CommandLineDebugAdapterHandle
import com.intellij.platform.dap.connection.DebugAdapterSocketConnection
import com.intellij.xdebugger.breakpoints.XBreakpoint
import com.intellij.xdebugger.breakpoints.XBreakpointProperties
import com.intellij.xdebugger.breakpoints.XBreakpointType
import java.io.IOException

internal object GodotAdapter : DebugAdapterId("kumikae-as3-godot", "Godot (AS3)")

internal class GameDebugArguments : DapLaunchArgumentsProvider {
    override fun isApplicable(executorId: String, profile: RunProfile): Boolean =
        executorId == DefaultDebugExecutor.EXECUTOR_ID &&
            (
                profile is GodotRunConfiguration || profile is WebRunConfiguration ||
                    profile is SimulatorRunConfiguration || profile is AndroidRunConfiguration
                )

    override fun getLaunchArguments(project: Project, profile: RunProfile): LaunchRequestArguments {
        val arguments = if (profile is GodotRunConfiguration && profile.options.debugPort.isNotBlank()) {
            val folder = profile.folder() ?: throw ExecutionException("The Godot project folder is missing.")
            GodotLaunch.debugArguments(folder, profile.options.scene)
        } else {
            emptyMap()
        }
        return LaunchRequestArguments(GodotAdapter, DapStartRequest.Launch, arguments)
    }
}

internal class GodotAdapterProvider : DebugAdapterSupportProvider<GodotAdapter> {
    override val adapterId = GodotAdapter

    override fun createDebugAdapterDescriptor(project: Project) = object : DebugAdapterDescriptor<GodotAdapter>() {
        override val id = GodotAdapter
        override fun createVirtualFileResolver() = GodotSourceResolver(project, super.createVirtualFileResolver())
        override val breakpointsDescription =
            DapBreakpointsDescription(As3LineBreakpoint::class.java, GodotExceptionBreakpoint::class.java)

        override suspend fun launchDebugAdapter(
            environment: ExecutionEnvironment,
            executionResult: ExecutionResult?,
            sessionId: String,
        ) = when (val profile = environment.runProfile) {
            is WebRunConfiguration -> CommandLineDebugAdapterHandle(profile.commandLine(true))

            is SimulatorRunConfiguration -> CommandLineDebugAdapterHandle(
                profile.debugCommandLine(environment.executionTarget),
            )

            is AndroidRunConfiguration -> CommandLineDebugAdapterHandle(
                profile.debugCommandLine(environment.executionTarget),
            )

            is GodotRunConfiguration -> if (profile.options.debugPort.isBlank()) {
                CommandLineDebugAdapterHandle(profile.debugCommandLine())
            } else {
                try {
                    DebugAdapterSocketConnection("127.0.0.1", profile.options.debugPort.toInt())
                } catch (error: IOException) {
                    throw ExecutionException("Cannot connect to the configured Godot debugger port.", error)
                }
            }

            else -> throw ExecutionException("Unsupported Kumikae debug configuration: " + profile.name)
        }
    }
}

// The DAP descriptor requires a type token. Godot exposes line breakpoints only.
private abstract class GodotExceptionBreakpoint :
    XBreakpointType<XBreakpoint<XBreakpointProperties<*>>, XBreakpointProperties<*>>(
        "kumikae-as3-exception",
        "AS3 exception",
    )
