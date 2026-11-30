package app.anicanon.kumikae.as3.run

import app.anicanon.kumikae.as3.PluginFiles
import app.anicanon.kumikae.as3.language.CompilerLocator
import app.anicanon.kumikae.as3.panel.SimulatorHost
import app.anicanon.kumikae.as3.panel.SimulatorToolWindowFactory
import app.anicanon.kumikae.as3.project.NewGameTargetListener
import app.anicanon.kumikae.as3.project.ProjectTemplate
import app.anicanon.kumikae.as3.settings.GameTargets
import app.anicanon.kumikae.as3.settings.GodotConfig
import app.anicanon.kumikae.as3.settings.IosTarget
import com.intellij.execution.DefaultExecutionResult
import com.intellij.execution.ExecutionException
import com.intellij.execution.ExecutionResult
import com.intellij.execution.ExecutionTarget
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
import com.intellij.execution.filters.TextConsoleBuilderFactory
import com.intellij.execution.process.KillableColoredProcessHandler
import com.intellij.execution.process.ProcessTerminatedListener
import com.intellij.execution.runners.ExecutionEnvironment
import com.intellij.execution.runners.ProgramRunner
import com.intellij.ide.util.PropertiesComponent
import com.intellij.openapi.application.ApplicationManager
import com.intellij.openapi.components.service
import com.intellij.openapi.options.SettingsEditor
import com.intellij.openapi.project.Project
import com.intellij.openapi.util.NotNullLazyValue
import org.jdom.Element
import java.nio.file.Files
import java.nio.file.Path

/** Reads configurations created before the unified Kumikae AS3 run type. */
class SimulatorConfigurationType :
    SimpleConfigurationType(
        "KumikaeAs3Simulator",
        "iOS (AS3)",
        "Install and launch an app on an iOS device or simulator",
        NotNullLazyValue.createValue { PluginFiles.mark },
    ) {
    override fun isApplicable(project: Project) = false

    override fun createTemplateConfiguration(project: Project): RunConfiguration =
        SimulatorRunConfiguration(project, this, "iOS")
}

class SimulatorRunOptions : RunConfigurationOptions() {
    private val bundleProperty = string("").provideDelegate(this, "bundle")
    private val appProperty = string("").provideDelegate(this, "appPath")

    private val deviceAppProperty = string("").provideDelegate(this, "deviceAppPath")
    var deviceAppPath: String
        get() = deviceAppProperty.getValue(this).orEmpty()
        set(value) = deviceAppProperty.setValue(this, value)

    private val presetProperty = string("").provideDelegate(this, "preset")
    var preset: String
        get() = presetProperty.getValue(this).orEmpty()
        set(value) = presetProperty.setValue(this, value)

    var bundle: String
        get() = bundleProperty.getValue(this).orEmpty()
        set(value) = bundleProperty.setValue(this, value)
    var appPath: String
        get() = appProperty.getValue(this).orEmpty()
        set(value) = appProperty.setValue(this, value)
}

class SimulatorRunConfiguration(project: Project, factory: ConfigurationFactory, name: String) :
    RunConfigurationBase<SimulatorRunOptions>(project, factory, name) {
    public override fun getOptions(): SimulatorRunOptions = super.getOptions() as SimulatorRunOptions

    override fun getOptionsClass(): Class<out RunConfigurationOptions> = SimulatorRunOptions::class.java

    override fun onNewConfigurationCreated() {
        if (options.bundle.isEmpty()) options.preset = NewGameTargetListener.prepare(this, "iOS", options.preset)
    }

    override fun readExternal(element: Element) {
        super.readExternal(element)
        val base = project.basePath?.let(Path::of) ?: return
        if (options.preset.isNotBlank() || options.appPath.isBlank()) return
        val generated = base.resolve(".build/ios/build/Build/Products/Debug-iphonesimulator")
        val matching = runCatching {
            val product = Path.of(options.appPath.replace("\$PROJECT_DIR\$", base.toString())).normalize()
            if (product.parent != generated || !product.fileName.toString().endsWith(".app")) return@runCatching null
            val text = base.resolve("export_presets.cfg").takeIf(Files::isRegularFile)?.let(Files::readString)
                ?: return@runCatching null
            GameTargets.presets(GodotConfig(text)).filter {
                it.platform == "iOS" && GameTargets.ios(text, it.name).bundle == options.bundle
            }.singleOrNull()
        }.getOrNull() ?: return
        options.preset = matching.name
        options.appPath = ""
        options.bundle = ""
    }

    override fun getConfigurationEditor(): SettingsEditor<out RunConfiguration> = SimulatorRunEditor()

    override fun canRunOn(target: ExecutionTarget) = target is SimulatorDestination ||
        target is IosExecutionTarget || target is IosUnavailableTarget ||
        (options.preset.isBlank() && options.bundle.isNotBlank() && super.canRunOn(target))

    override fun checkConfiguration() {
        if (NewGameTargetListener.isPending(this)) return
        try {
            target()
        } catch (error: Exception) {
            throw RuntimeConfigurationError(error.message ?: "Cannot read the iOS target.")
        }
    }

    private fun selectedTarget(): IosTarget? = try {
        target()
    } catch (error: Exception) {
        throw ExecutionException(error.message ?: "Cannot read the iOS target.", error)
    }

    private fun deviceCommand(
        folder: Path,
        destination: IosExecutionTarget,
        target: IosTarget?,
        bundle: String,
    ): GeneralCommandLine {
        if (!destination.isReady) throw ExecutionException("Connect and unlock the selected iOS device.")
        return IosDeviceLaunch.commandLine(folder, destination.device, target, bundle, options.deviceAppPath)
    }

    fun debugCommandLine(destination: ExecutionTarget): GeneralCommandLine {
        if (destination is IosUnavailableTarget) throw ExecutionException(destination.displayName)
        val folder = project.basePath?.let(Path::of) ?: throw ExecutionException("Open the game project.")
        val native = PluginFiles.native() ?: throw ExecutionException("Reinstall the plugin with the iOS runtime.")
        val godot = IdeGodot.find() ?: throw ExecutionException("Install Godot to debug the game.")
        val target = selectedTarget()
        val bundle = target?.bundle ?: options.bundle
        if (destination is IosExecutionTarget) {
            return mobileDebugCommand(
                folder,
                native,
                godot,
                deviceCommand(folder, destination, target, bundle),
                deviceNetwork = true,
            )
        }
        if (destination !is SimulatorDestination) {
            throw ExecutionException("Choose an available iOS device or simulator in the Run toolbar.")
        }
        val launch = GeneralCommandLine(
            "/usr/bin/python3", "-I", "-u", native.resolve("tools/ios_simulator_debug.py").toString(),
            "--project", folder.toString(), "--device", destination.device.id, "--bundle", bundle,
        )
        if (target != null) {
            val template = simulatorTemplate(folder, target, native, CompilerLocator.findForProject(folder))
            launch.addParameters(
                "--godot", godot.toString(), "--template", template.toString(),
                "--library", native.resolve("ios").toString(),
                "--preset", target.name, "--section", target.section,
            )
        } else if (options.appPath.isNotBlank()) {
            launch.addParameters("--app", folder.resolve(options.appPath).toString())
        }
        return mobileDebugCommand(folder, native, godot, launch)
    }

    override fun getState(executor: Executor, environment: ExecutionEnvironment): RunProfileState {
        if (executor.id == DefaultDebugExecutor.EXECUTOR_ID) return EmptyRunProfileState.INSTANCE
        val target = selectedTarget()
        val destination = environment.executionTarget
        val bundle = target?.bundle ?: options.bundle
        if (destination is IosUnavailableTarget) throw ExecutionException(destination.displayName)
        if (destination is IosExecutionTarget) {
            val folder = project.basePath?.let(Path::of) ?: throw ExecutionException("Open the game project.")
            return object : CommandLineState(environment) {
                override fun startProcess() = KillableColoredProcessHandler(
                    deviceCommand(folder, destination, target, bundle),
                ).also(ProcessTerminatedListener::attach)
            }
        }
        if (target != null && destination !is SimulatorDestination) {
            throw ExecutionException("Choose an available iOS device or simulator in the Run toolbar.")
        }
        val appPath = if (target == null) options.appPath else ""
        return object : RunProfileState {
            override fun execute(executor: Executor?, runner: ProgramRunner<*>): ExecutionResult {
                val handler = SimulatorProcessHandler(
                    project.service<SimulatorHost>().repository,
                    bundle,
                    appPath,
                    builder(target),
                    sources(),
                    (environment.executionTarget as? SimulatorDestination)?.device?.id,
                )
                val console = TextConsoleBuilderFactory.getInstance().createBuilder(project).console
                console.attachToProcess(handler)
                // The app appears in the panel, so the panel comes forward with it.
                ApplicationManager.getApplication().invokeLater {
                    if (!project.isDisposed) SimulatorToolWindowFactory.showIos(project)
                }
                return DefaultExecutionResult(console, handler)
            }
        }
    }

    /** The game's own folder, where its scripts are edited: empty where the project is not a Godot game. */
    private fun sources(): String =
        project.basePath?.takeIf { Files.isRegularFile(Path.of(it, "project.godot")) }.orEmpty()

    /**
     * How the game is built for the Simulator when no app is named: from the project's own iOS export
     * preset. Null where there is none, and the run then launches what is already installed.
     */
    private fun target(): IosTarget? {
        if (options.preset.isEmpty() && options.bundle.isNotBlank()) return null
        val base = requireNotNull(project.basePath) { "Open the Godot project directory." }
        val path = Path.of(base, "export_presets.cfg")
        require(Files.isRegularFile(path)) { "Add an iOS target to this game first." }
        return GameTargets.ios(Files.readString(path), options.preset)
    }

    private fun builder(target: IosTarget?): (((String, Boolean) -> Unit) -> String)? {
        val folder =
            project.basePath?.let(Path::of)?.takeIf { target != null || IosSimulatorBuild.canBuild(it) } ?: return null
        val native = PluginFiles.native()
        val compiler = CompilerLocator.findForProject(folder)
        return { say ->
            val godot = IdeGodot.find()
                ?: error("Godot was not found: it writes the Xcode project. Install it or put it on the search path.")
            val template = simulatorTemplate(folder, target, native, compiler)
            val library = IosSimulatorBuild.findLibrary(ProjectTemplate.libraryBeside(compiler), native)
            IosSimulatorBuild(folder, godot, template, library, target).build(say)
        }
    }

    private fun simulatorTemplate(folder: Path, target: IosTarget?, native: Path?, compiler: Path?): Path {
        val home = Path.of(System.getProperty("user.home"))
        val settings = PropertiesComponent.getInstance()
        return target?.template?.takeIf { it.isNotBlank() }?.let {
            folder.resolve(it.removePrefix("res://")).also { path ->
                check(Files.isRegularFile(path)) { "The selected Godot preset's debug template is missing: $it" }
            }
        } ?: IosSimulatorBuild.findTemplate(settings.getValue(TEMPLATE_PATH).orEmpty(), home, compiler)
            ?: native?.resolve("ios-with-arm64-simulator.zip")?.takeIf(Files::isRegularFile)
            ?: error(
                "The iOS Simulator needs one of Godot's export templates with a library for Apple silicon, " +
                    "which Godot does not publish. Build it once with " +
                    "compiler/tests/build_ios_simulator_template.sh and keep it as " +
                    "~/Library/Application Support/Kumikae AS3/ios-with-arm64-simulator.zip.",
            )
    }

    private companion object {
        const val TEMPLATE_PATH = "kumikae.as3.iosSimulatorTemplate"
    }
}
