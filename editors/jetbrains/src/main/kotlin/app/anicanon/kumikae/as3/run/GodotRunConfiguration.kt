package app.anicanon.kumikae.as3.run

import app.anicanon.kumikae.as3.PluginFiles
import com.intellij.execution.ExecutionException
import com.intellij.execution.Executor
import com.intellij.execution.configuration.EmptyRunProfileState
import com.intellij.execution.configurations.CommandLineState
import com.intellij.execution.configurations.ConfigurationFactory
import com.intellij.execution.configurations.GeneralCommandLine
import com.intellij.execution.configurations.RunConfiguration
import com.intellij.execution.configurations.RunConfigurationBase
import com.intellij.execution.configurations.RunConfigurationOptions
import com.intellij.execution.configurations.RunProfileState
import com.intellij.execution.configurations.RuntimeConfigurationError
import com.intellij.execution.configurations.SimpleConfigurationType
import com.intellij.execution.executors.DefaultDebugExecutor
import com.intellij.execution.process.KillableColoredProcessHandler
import com.intellij.execution.process.ProcessHandler
import com.intellij.execution.process.ProcessTerminatedListener
import com.intellij.execution.runners.ExecutionEnvironment
import com.intellij.openapi.options.SettingsEditor
import com.intellij.openapi.project.Project
import com.intellij.openapi.util.NotNullLazyValue
import java.nio.file.Path

/** "Godot (AS3)": runs the project's game on this computer, with what it prints in the Run window. */
class GodotConfigurationType :
    SimpleConfigurationType(
        ID,
        "Godot (AS3)",
        "Run the project's game with Godot",
        NotNullLazyValue.createValue { PluginFiles.mark },
    ) {
    override fun isApplicable(project: Project) = false

    override fun createTemplateConfiguration(project: Project): RunConfiguration =
        GodotRunConfiguration(project, this, "Godot")

    companion object {
        const val ID = "KumikaeAs3Godot"
    }
}

class GodotRunOptions : RunConfigurationOptions() {
    private val godotProperty = string("").provideDelegate(this, "godot")
    private val folderProperty = string("").provideDelegate(this, "projectFolder")
    private val sceneProperty = string("").provideDelegate(this, "scene")

    private val portProperty = string("").provideDelegate(this, "debugPort")

    var debugPort: String
        get() = portProperty.getValue(this).orEmpty()
        set(value) = portProperty.setValue(this, value)

    var godot: String
        get() = godotProperty.getValue(this).orEmpty()
        set(value) = godotProperty.setValue(this, value)
    var projectFolder: String
        get() = folderProperty.getValue(this).orEmpty()
        set(value) = folderProperty.setValue(this, value)
    var scene: String
        get() = sceneProperty.getValue(this).orEmpty()
        set(value) = sceneProperty.setValue(this, value)
}

class GodotRunConfiguration(project: Project, factory: ConfigurationFactory, name: String) :
    RunConfigurationBase<GodotRunOptions>(project, factory, name) {
    public override fun getOptions(): GodotRunOptions = super.getOptions() as GodotRunOptions

    override fun getOptionsClass(): Class<out RunConfigurationOptions> = GodotRunOptions::class.java

    override fun getConfigurationEditor(): SettingsEditor<out RunConfiguration> = GodotRunEditor()

    private fun godot(): Path? = IdeGodot.find(options.godot)

    /** The folder that was set, or the project's own. */
    fun folder(): Path? = options.projectFolder.trim().ifEmpty { project.basePath.orEmpty() }
        .takeIf { it.isNotEmpty() }?.let(Path::of)

    fun debugCommandLine(): GeneralCommandLine {
        val root = folder() ?: throw ExecutionException("The Godot project folder is missing.")
        val engine = godot() ?: throw ExecutionException("Install Godot to debug the game.")
        val native =
            PluginFiles.native() ?: throw ExecutionException("The Kumikae debugger is missing from the plugin.")
        val tools = native.resolve("tools")
        val scene = GodotLaunch.debugArguments(root, options.scene).getValue("scene").toString()
        return GeneralCommandLine(
            "python3", "-I", "-u", tools.resolve("mobile_debug_adapter.py").toString(),
            "--project", root.toString(), "--godot", engine.toString(), "--",
            "python3", "-I", "-u", tools.resolve("desktop_debug_launch.py").toString(),
            root.toString(), native.toString(), engine.toString(), scene,
        ).withWorkDirectory(root.toFile())
    }

    override fun checkConfiguration() {
        if (godot() == null) throw RuntimeConfigurationError("Godot was not found. Set its path in this configuration.")
        if (options.debugPort.isNotBlank() && options.debugPort.toIntOrNull() !in 1..65535) {
            throw RuntimeConfigurationError("The Godot debugger port must be between 1 and 65535.")
        }
        if (folder()?.resolve("project.godot")?.toFile()?.isFile != true) {
            throw RuntimeConfigurationError("The folder has no project.godot.")
        }
    }

    override fun getState(executor: Executor, environment: ExecutionEnvironment): RunProfileState {
        if (executor.id == DefaultDebugExecutor.EXECUTOR_ID) return EmptyRunProfileState.INSTANCE
        return object : CommandLineState(environment) {
            override fun startProcess(): ProcessHandler {
                val godot =
                    godot() ?: throw ExecutionException("Godot was not found. Set its path in the run configuration.")
                val folder = folder() ?: throw ExecutionException("The project has no folder.")
                val line = GeneralCommandLine(GodotLaunch.command(godot, folder, options.scene))
                    .withWorkDirectory(folder.toFile())
                return KillableColoredProcessHandler(line).also(ProcessTerminatedListener::attach)
            }
        }
    }
}
