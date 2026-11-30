package app.anicanon.kumikae.as3.debugger

import app.anicanon.kumikae.as3.language.As3FileType
import com.intellij.openapi.project.Project
import com.intellij.openapi.vfs.LocalFileSystem
import com.intellij.openapi.vfs.VirtualFile
import com.intellij.openapi.vfs.VirtualFileManager
import com.intellij.platform.dap.DapVirtualFileResolver
import com.intellij.xdebugger.XDebuggerUtil
import com.intellij.xdebugger.XSourcePosition
import com.intellij.xdebugger.breakpoints.XBreakpoint
import com.intellij.xdebugger.breakpoints.XBreakpointProperties
import com.intellij.xdebugger.breakpoints.XLineBreakpoint
import com.intellij.xdebugger.breakpoints.XLineBreakpointType
import java.io.IOException
import java.nio.file.Path

private fun realPath(path: Path): Path? = try {
    path.toRealPath()
} catch (_: IOException) {
    null
}

internal class As3LineBreakpoint : XLineBreakpointType<XBreakpointProperties<*>>("kumikae-as3-line", "AS3 line") {
    override fun canPutAt(file: VirtualFile, line: Int, project: Project) = file.fileType == As3FileType.INSTANCE
    override fun createBreakpointProperties(file: VirtualFile, line: Int): XBreakpointProperties<*>? = null

    // Godot validates breakpoint paths against the real project directory, including symlinked parents.
    override fun getSourcePosition(breakpoint: XBreakpoint<XBreakpointProperties<*>>): XSourcePosition? {
        val line = breakpoint as? XLineBreakpoint<*> ?: return null
        val file = VirtualFileManager.getInstance().findFileByUrl(line.fileUrl) ?: return null
        val path = realPath(file.toNioPath()) ?: return null
        val source = LocalFileSystem.getInstance().findFileByNioFile(path) ?: return null
        return XDebuggerUtil.getInstance().createPosition(source, line.line)
    }
}

internal class GodotSourceResolver(project: Project, private val fallback: DapVirtualFileResolver) :
    DapVirtualFileResolver {
    private val folder = project.basePath?.let(Path::of)
    private val realFolder = folder?.let(::realPath)

    override fun resolve(path: String): VirtualFile? {
        val source = fallback.resolve(path) ?: return null
        val file = source.toNioPath()
        if (folder == null || realFolder == null || folder == realFolder || !file.startsWith(realFolder)) return source
        return LocalFileSystem.getInstance().findFileByNioFile(folder.resolve(realFolder.relativize(file))) ?: source
    }
}
