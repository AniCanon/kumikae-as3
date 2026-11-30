package app.anicanon.kumikae.as3.panel

import com.intellij.ui.SimpleTextAttributes
import com.intellij.xdebugger.frame.XCompositeNode
import com.intellij.xdebugger.frame.XDebuggerTreeNodeHyperlink
import com.intellij.xdebugger.frame.XValueChildrenList
import com.intellij.xdebugger.frame.XValueContainer
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit
import javax.swing.Icon

/** Read the variables supplied to the same tree that the IDE shows in a paused session. */
internal object UiProbeDebuggerVariables {
    fun children(container: XValueContainer): Map<String, XValueContainer> {
        val result = CompletableFuture<Map<String, XValueContainer>>()
        val values = linkedMapOf<String, XValueContainer>()
        val receiver = object : XCompositeNode {
            override fun isObsolete() = result.isDone

            override fun addChildren(children: XValueChildrenList, last: Boolean) {
                for (i in 0 until children.size()) values[children.getName(i)] = children.getValue(i)
                for (group in children.topGroups + children.bottomGroups) values[group.name] = group
                for (value in children.topValues) values[value.name] = value
                if (last) result.complete(values.toMap())
            }

            override fun setErrorMessage(error: String) {
                result.completeExceptionally(IllegalStateException(error))
            }

            override fun setErrorMessage(error: String, link: XDebuggerTreeNodeHyperlink?) = setErrorMessage(error)
            override fun tooManyChildren(remaining: Int) = Unit
            override fun setAlreadySorted(alreadySorted: Boolean) = Unit
            override fun setMessage(
                text: String,
                icon: Icon?,
                attributes: SimpleTextAttributes,
                link: XDebuggerTreeNodeHyperlink?,
            ) = Unit
        }
        UiProbeDispatch.edt { container.computeChildren(receiver) }
        return result.get(20, TimeUnit.SECONDS)
    }
}
