package app.anicanon.kumikae.as3.debugger

import com.intellij.openapi.application.ApplicationManager
import com.intellij.openapi.util.text.StringUtil
import com.intellij.platform.dap.DapCommandProcessor
import com.intellij.platform.dap.DapStackFrame
import com.intellij.platform.dap.DapThread
import com.intellij.platform.dap.DapVariable
import com.intellij.platform.dap.xdebugger.AbstractDapXValue
import com.intellij.platform.dap.xdebugger.DefaultDapXDebuggerPresentationFactory
import com.intellij.platform.dap.xdebugger.DefaultDapXStackFrame
import com.intellij.xdebugger.XDebugSession
import com.intellij.xdebugger.XExpression
import com.intellij.xdebugger.frame.XNamedValue
import com.intellij.xdebugger.frame.XValueModifier
import com.intellij.xdebugger.frame.presentation.XRegularValuePresentation
import kotlinx.coroutines.future.asCompletableFuture
import kotlinx.coroutines.future.await
import org.eclipse.lsp4j.debug.SetExpressionArguments
import javax.swing.Icon

/** Keep the originating frame with each row, even when two frames contain the same local name. */
internal class As3DebuggerValues(private val session: XDebugSession) : DefaultDapXDebuggerPresentationFactory() {
    override fun createStackFrame(commandProcessor: DapCommandProcessor, thread: DapThread, frame: DapStackFrame) =
        DefaultDapXStackFrame(FrameValues(session, frame.id), commandProcessor, thread, frame)
}

private class FrameValues(private val session: XDebugSession, private val frameId: Int) :
    DefaultDapXDebuggerPresentationFactory() {
    override fun createValue(commandProcessor: DapCommandProcessor, variable: DapVariable, icon: Icon?): XNamedValue {
        val path = variable.evaluateName
        if (path.isNullOrBlank() || variable.attributes?.contains("readOnly") == true) {
            return super.createValue(commandProcessor, variable, icon)
        }
        return object : AbstractDapXValue(this, commandProcessor, variable, icon) {
            override fun createValuePresentation(variable: DapVariable, isStructured: Boolean, isLazy: Boolean) =
                XRegularValuePresentation(variable.value, variable.type)

            override fun getModifier() = object : XValueModifier() {
                override fun getInitialValueEditorText(): String = when (variable.type) {
                    "String", "StringName", "NodePath" -> StringUtil.wrapWithDoubleQuote(
                        StringUtil.escapeStringCharacters(variable.value),
                    )

                    "Boolean", "bool", "int", "uint", "byte", "null", "undefined" -> variable.value

                    else -> path
                }

                override fun setValue(expression: XExpression, callback: XModificationCallback) {
                    val args = SetExpressionArguments().apply {
                        this.frameId = this@FrameValues.frameId
                        this.expression = path
                        value = expression.expression
                    }
                    commandProcessor.submitCommandAsync { server.setExpression(args).await() }.asCompletableFuture()
                        .whenComplete { _, error ->
                            ApplicationManager.getApplication().invokeLater {
                                if (error == null) {
                                    callback.valueModified()
                                    if (session.isSuspended) session.rebuildViews()
                                } else {
                                    callback.errorOccurred(
                                        error.cause?.message ?: error.message ?: "Unable to change this value.",
                                    )
                                }
                            }
                        }
                }
            }
        }
    }
}
