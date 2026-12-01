package app.anicanon.kumikae.as3.debugger

import app.anicanon.kumikae.as3.run.AndroidRunConfiguration
import app.anicanon.kumikae.as3.run.GodotRunConfiguration
import app.anicanon.kumikae.as3.run.SimulatorRunConfiguration
import com.intellij.execution.ExecutionResult
import com.intellij.execution.runners.ExecutionEnvironment
import com.intellij.platform.dap.DapDebugSession
import com.intellij.platform.dap.DapStartRequest
import com.intellij.platform.dap.DebugAdapterDescriptor
import com.intellij.platform.dap.xdebugger.DapXDebugProcess
import com.intellij.xdebugger.XDebugSession
import kotlinx.coroutines.CoroutineScope

/** The managed native adapter can change values in a live frame. */
internal abstract class GodotSessionDescriptor : DebugAdapterDescriptor<GodotAdapter>() {
    override fun createXDebugProcess(
        session: XDebugSession,
        dapDebugSession: DapDebugSession,
        xDebugProcessScope: CoroutineScope,
        globalScope: CoroutineScope,
        debugAdapterDescriptor: DebugAdapterDescriptor<*>,
        executionEnvironment: ExecutionEnvironment,
        executionResult: ExecutionResult?,
        startRequestType: DapStartRequest,
        startRequestArguments: Map<String, Any?>,
    ): DapXDebugProcess {
        val profile = executionEnvironment.runProfile
        val editable = profile is AndroidRunConfiguration || profile is SimulatorRunConfiguration ||
            (profile is GodotRunConfiguration && profile.options.debugPort.isBlank())
        return object : DapXDebugProcess(
            session, dapDebugSession, xDebugProcessScope, globalScope, debugAdapterDescriptor,
            executionEnvironment, executionResult, startRequestType, startRequestArguments,
        ) {
            override val presentationFactory = if (editable) As3DebuggerValues(session) else super.presentationFactory
        }
    }
}
