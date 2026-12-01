package app.anicanon.kumikae.as3.panel

import com.intellij.xdebugger.XDebugSession
import com.intellij.xdebugger.XDebuggerUtil
import com.intellij.xdebugger.evaluation.EvaluationMode
import com.intellij.xdebugger.evaluation.XDebuggerEvaluator
import com.intellij.xdebugger.frame.XFullValueEvaluator
import com.intellij.xdebugger.frame.XStackFrame
import com.intellij.xdebugger.frame.XValue
import com.intellij.xdebugger.frame.XValueModifier
import com.intellij.xdebugger.frame.XValueNode
import com.intellij.xdebugger.frame.XValuePlace
import com.intellij.xdebugger.frame.presentation.XValuePresentation
import com.intellij.xdebugger.impl.XDebugSessionImpl
import com.intellij.xdebugger.impl.ui.tree.nodes.XValuePresentationUtil
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit
import javax.swing.Icon

/** Drives Evaluate Expression and Set Value through the debugger objects used by Rider's Variables view. */
internal object UiProbeDebuggerInspection {
    fun verify(session: XDebugSession, frame: XStackFrame, stopIndex: Int): String {
        if (stopIndex == 0) {
            UiProbeDispatch.edt {
                val watch = XDebuggerUtil.getInstance().createExpression(
                    "saved + id",
                    null,
                    null,
                    EvaluationMode.EXPRESSION,
                )
                checkNotNull((session as XDebugSessionImpl).sessionTab).watchesView.addWatchExpression(watch, -1, false)
            }
            val self = evaluate(frame, "this")
            check("marker" in UiProbeDebuggerVariables.children(self)) { "Cannot expand this to its AS3 fields" }
            val original = text(evaluate(frame, "saved + id"))
            check(original.toDoubleOrNull() == 11.0) { "Incorrect arithmetic watch: $original" }
            val scope = UiProbeDebuggerVariables.children(frame).entries.single { it.key.equals("locals", true) }.value
            val local = UiProbeDebuggerVariables.children(scope).getValue("saved") as XValue
            val changed = CompletableFuture<Unit>()
            val modifier = checkNotNull(local.modifierAsync.get(15, TimeUnit.SECONDS)) { "Set Value is unavailable" }
            check(modifier.initialValueEditorText == "10") { "The value editor should open with the current integer" }
            UiProbeDispatch.edt {
                val expression = XDebuggerUtil.getInstance().createExpression(
                    "40 + 2",
                    null,
                    null,
                    EvaluationMode.EXPRESSION,
                )
                modifier.setValue(
                    expression,
                    object : XValueModifier.XModificationCallback {
                        override fun valueModified() {
                            changed.complete(Unit)
                        }

                        override fun errorOccurred(errorMessage: String) {
                            changed.completeExceptionally(IllegalStateException(errorMessage))
                        }
                    },
                )
            }
            changed.get(15, TimeUnit.SECONDS)
        }
        val watch = text(evaluate(frame, "saved + id"))
        check(watch.toDoubleOrNull() == 43.0) { "Live watch expected 43 after editing saved, got $watch" }
        return "saved + id = $watch"
    }

    private fun evaluate(frame: XStackFrame, expression: String): XValue {
        val result = CompletableFuture<XValue>()
        val evaluator = checkNotNull(frame.evaluator) { "Rider did not supply a frame evaluator" }
        UiProbeDispatch.edt {
            evaluator.evaluate(
                expression,
                object : XDebuggerEvaluator.XEvaluationCallback {
                    override fun evaluated(value: XValue) {
                        result.complete(value)
                    }

                    override fun errorOccurred(errorMessage: String) {
                        result.completeExceptionally(IllegalStateException(errorMessage))
                    }
                },
                frame.sourcePosition,
            )
        }
        return result.get(15, TimeUnit.SECONDS)
    }

    private fun text(value: XValue): String {
        val result = CompletableFuture<String>()
        val receiver = object : XValueNode {
            override fun isObsolete() = result.isDone

            override fun setPresentation(icon: Icon?, type: String?, value: String, hasChildren: Boolean) {
                result.complete(value)
            }

            override fun setPresentation(icon: Icon?, presentation: XValuePresentation, hasChildren: Boolean) {
                result.complete(XValuePresentationUtil.computeValueText(presentation))
            }

            override fun setFullValueEvaluator(fullValueEvaluator: XFullValueEvaluator) = Unit
        }
        UiProbeDispatch.edt { value.computePresentation(receiver, XValuePlace.TREE) }
        return result.get(15, TimeUnit.SECONDS)
    }
}
