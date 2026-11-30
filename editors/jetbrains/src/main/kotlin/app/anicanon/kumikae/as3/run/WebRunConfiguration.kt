package app.anicanon.kumikae.as3.run

import app.anicanon.kumikae.as3.PluginFiles
import com.intellij.execution.ExecutionException
import com.intellij.execution.Executor
import com.intellij.execution.configuration.EmptyRunProfileState
import com.intellij.execution.configurations.CommandLineState
import com.intellij.execution.configurations.ConfigurationFactory
import com.intellij.execution.configurations.GeneralCommandLine
import com.intellij.execution.configurations.RunProfileState
import com.intellij.execution.executors.DefaultDebugExecutor
import com.intellij.execution.process.KillableColoredProcessHandler
import com.intellij.execution.process.ProcessTerminatedListener
import com.intellij.execution.runners.ExecutionEnvironment
import com.intellij.openapi.project.Project

class WebRunConfiguration(project: Project, factory: ConfigurationFactory, name: String) :
    PresetRunConfiguration(project, factory, name, "Web") {
    fun commandLine(debugWorkers: Boolean): GeneralCommandLine {
        val root = project.basePath ?: throw ExecutionException("Open the Godot project directory.")
        val native = PluginFiles.native() ?: throw ExecutionException("Install the Kumikae Web runtime.")
        val godot = IdeGodot.find() ?: throw ExecutionException("Install Godot to export the game.")
        val script = if (debugWorkers) "web_debug_adapter.py" else "web_game.py"
        val command = GeneralCommandLine(
            "python3",
            "-I",
            "-u",
            native.resolve("tools").resolve(script).toString(),
            root,
            native.toString(),
            godot.toString(),
            selectedPreset(),
        )
        if (options.isolatedPreview) command.addParameter("--isolated")
        return command
    }

    override fun getState(executor: Executor, environment: ExecutionEnvironment): RunProfileState {
        if (executor.id == DefaultDebugExecutor.EXECUTOR_ID) return EmptyRunProfileState.INSTANCE
        return object : CommandLineState(environment) {
            override fun startProcess() =
                KillableColoredProcessHandler(commandLine(false)).also(ProcessTerminatedListener::attach)
        }
    }
}
