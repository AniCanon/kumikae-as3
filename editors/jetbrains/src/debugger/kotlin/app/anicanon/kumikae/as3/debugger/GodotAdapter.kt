package app.anicanon.kumikae.as3.debugger

import app.anicanon.kumikae.as3.run.GodotLaunch
import app.anicanon.kumikae.as3.run.GodotRunConfiguration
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
            (profile is GodotRunConfiguration || profile is WebRunConfiguration)

    override fun getLaunchArguments(project: Project, profile: RunProfile): LaunchRequestArguments {
        if (profile is WebRunConfiguration) {
            return LaunchRequestArguments(
                GodotAdapter,
                DapStartRequest.Launch,
                emptyMap(),
            )
        }
        val game = profile as GodotRunConfiguration
        val folder = game.folder() ?: throw ExecutionException("The Godot project folder is missing.")
        return LaunchRequestArguments(
            GodotAdapter,
            DapStartRequest.Launch,
            GodotLaunch.debugArguments(folder, game.options.scene),
        )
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
        ) = try {
            val profile = environment.runProfile
            if (profile is WebRunConfiguration) {
                CommandLineDebugAdapterHandle(profile.commandLine(true))
            } else {
                val port = (profile as GodotRunConfiguration).options.debugPort.toIntOrNull() ?: 6006
                DebugAdapterSocketConnection("127.0.0.1", port)
            }
        } catch (error: IOException) {
            throw ExecutionException(
                "Open this project in Godot and check the debugger port in the Game configuration.",
                error,
            )
        }
    }
}

// The DAP descriptor requires a type token. Godot exposes line breakpoints only.
private abstract class GodotExceptionBreakpoint :
    XBreakpointType<XBreakpoint<XBreakpointProperties<*>>, XBreakpointProperties<*>>(
        "kumikae-as3-exception",
        "AS3 exception",
    )
