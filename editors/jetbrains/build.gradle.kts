import org.jetbrains.intellij.platform.gradle.tasks.PrepareSandboxTask
import org.jetbrains.intellij.platform.gradle.tasks.RunIdeTask
import org.jlleitschuh.gradle.ktlint.KtlintExtension
import java.time.Duration

plugins {
    kotlin("jvm") version "2.4.10"
    kotlin("plugin.compose") version "2.4.10"
    id("org.jetbrains.intellij.platform") version "2.20.0"
    id("org.jlleitschuh.gradle.ktlint") version "14.2.0"
}

group = "app.anicanon.kumikae.as3"
version = "0.2.13"

repositories {
    mavenCentral()
    google()
    maven("https://packages.jetbrains.team/maven/p/cmp/dev") {
        content { includeGroup("org.jetbrains.compose.swing") }
    }
    intellijPlatform { defaultRepositories() }
}

val riderHome = providers.environmentVariable("RIDER_HOME").orElse("/Applications/Rider.app")
val lsp4ijVersion = "0.21.0"
val ideaHome = providers.environmentVariable("IDEA_HOME").orElse("/Applications/IntelliJ IDEA.app")
dependencies {
    implementation(project(":core")) {
        // The IDE supplies Kotlin at runtime; the standalone core distribution carries its own copy.
        exclude(group = "org.jetbrains.kotlin", module = "kotlin-stdlib")
    }
    implementation("org.jetbrains.compose.swing:swing-ui:0.1.0-alpha06")
    intellijPlatform {
        local(riderHome.get())
        bundledPlugin("org.jetbrains.plugins.textmate")
        bundledModule("intellij.platform.lsp")
        bundledModule("intellij.platform.dap")
        bundledPlugin("intellij.testRunner.plugin")
        plugin("com.redhat.devtools.lsp4ij", lsp4ijVersion)
        pluginVerifier()
    }
    testImplementation(kotlin("test"))
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.junit.jupiter:junit-jupiter:5.12.2")
    testRuntimeOnly("org.junit.platform:junit-platform-launcher")
    testRuntimeOnly("org.junit.vintage:junit-vintage-engine:5.12.2")
}

allprojects {
    apply(plugin = "org.jlleitschuh.gradle.ktlint")
    extensions.configure<KtlintExtension> { version.set("1.8.0") }
}

kotlin { jvmToolchain(25) }
// Ship the same iOS build script that a person can run from tools/.
sourceSets.main { resources.srcDir("tools") }
tasks.buildPlugin { dependsOn(tasks.ktlintCheck, project(":core").tasks.named("ktlintCheck")) }
intellijPlatform {
    buildSearchableOptions = false
    pluginConfiguration {
        name = "Kumikae AS3"
        changeNotes = """
            <h3>New</h3>
            <ul>
              <li><b>AS3 debugging.</b> Expand AS3 objects, Godot nodes and vectors, evaluate watches, and
                change live values at a breakpoint on desktop, iOS and Android.</li>
              <li><b>Web.</b> Build, run and test games in a browser. New games get a Web export preset, and
                gameplay tests run in headless Chrome or Chromium. Scripts reload in the browser as you save.</li>
              <li><b>Native code in macOS exports.</b> Release exports build the scripts into the app. Without
                Xcode's command line tools, an export falls back to the interpreter and says so.</li>
              <li><b>Language.</b> Fixed-length typed arrays, <code>float</code> and <code>byte</code> vectors,
                typed callback signatures, and Godot's methods and classes as values.</li>
              <li><b>Completion</b> shows Godot and AS3 documentation, with compile-checked examples.</li>
              <li><b>Run targets.</b> Adding a target sets up its Godot preset. Companion devices appear in the
                Devices panel, and target settings are in Build &amp; Release.</li>
              <li><b>Godot's Script editor</b> highlights and completes ActionScript.</li>
            </ul>
            <h3>Faster</h3>
            <ul>
              <li>Untyped and by-name code, and native calls into Godot, are much faster.</li>
            </ul>
            <h3>Fixed</h3>
            <ul>
              <li>Run presets load off the UI thread, and preset file errors show in the target editor.</li>
              <li>Settings, concurrency and platform API fixes in the plugin.</li>
              <li>AS3 names in the wizard are checked against the compiler's reserved words.</li>
              <li>A freed Godot object read by a computed name raises the null error instead of misbehaving.</li>
              <li>Hardened the interpreter, the binary IR loader, the language server and the Godot extension.</li>
            </ul>
        """.trimIndent()
        ideaVersion {
            // Runtime probes and verification cover the installed IDEA and Rider endpoints.
            sinceBuild = "261.22158.277"
            untilBuild = "262.10968.170"
        }
    }
    pluginVerification {
        ides {
            local(riderHome.get())
            local(ideaHome.get())
        }
    }
}

intellijPlatformTesting.runIde.register("runIdea") {
    localPath = ideaHome.map { file(it) }
    plugins {
        plugin("com.redhat.devtools.lsp4ij", lsp4ijVersion)
    }
}

intellijPlatformTesting.runIde.register("runIdeaWithoutLsp4ij") {
    localPath = ideaHome.map { file(it) }
    plugins { disablePlugin("com.redhat.devtools.lsp4ij") }
    task { environment("KUMIKAE_MISSING_CLIENT_PROBE", "1") }
}

intellijPlatformTesting.runIde.register("runRiderWithoutLsp4ij") {
    localPath = riderHome.map { file(it) }
    plugins { disablePlugin("com.redhat.devtools.lsp4ij") }
}

// LSP4IJ supplies its own LSP4J classes. Keep the IDEA adapter out of the native Rider client's loader.
val ideaAdapter = sourceSets.create("ideaAdapter") {
    compileClasspath += sourceSets.main.get().compileClasspath
}
kotlin.target.compilations.named(ideaAdapter.name) { associateWith(kotlin.target.compilations.getByName("main")) }
kotlin.target.compilations.named("test") { associateWith(kotlin.target.compilations.getByName(ideaAdapter.name)) }
val ideaAdapterJar = tasks.register<Jar>("ideaAdapterJar") {
    archiveFileName = "kumikae.as3.lsp4ij.jar"
    from(ideaAdapter.output)
}
tasks.withType<PrepareSandboxTask>().configureEach {
    from(ideaAdapterJar) { into("${intellijPlatform.projectName.get()}/lib/modules") }
}

// DAP is a bundled platform module. Load the debugger only in IDEs which provide it.
val debugger = sourceSets.create("debugger") {
    compileClasspath += sourceSets.main.get().compileClasspath
}
kotlin.target.compilations.named(debugger.name) { associateWith(kotlin.target.compilations.getByName("main")) }
val debuggerJar = tasks.register<Jar>("debuggerJar") {
    archiveFileName = "kumikae.as3.debugger.jar"
    from(debugger.output)
}
tasks.withType<PrepareSandboxTask>().configureEach {
    from(debuggerJar) { into("${intellijPlatform.projectName.get()}/lib/modules") }
}

tasks.test { useJUnitPlatform() }

// Opt-in UI probe is a second plugin, never part of the distributable plugin ZIP.
val uiProbeJar = tasks.register<Jar>("uiProbeJar") {
    dependsOn(tasks.testClasses)
    archiveBaseName = "kumikae-as3-ui-probe"
    from(sourceSets.test.get().output) { include("**/UiProbe*.class") }
    from("src/uiProbe/plugin.xml") { into("META-INF") }
}
// This starter has its own descriptor and no Kumikae dependency, so it also runs with Kumikae disabled.
val reopenProbeJar = tasks.register<Jar>("reopenProbeJar") {
    archiveBaseName = "rider-reopen-probe"
    from(sourceSets.test.get().output) {
        for (type in listOf(
            "RiderReopenStarter",
            "UiProbeRiderReopen",
            "UiProbeRiderPanels",
            "UiProbeRetention",
            "UiProbeDispatch",
            "UiProbeHeap",
            "UiProbeFeedbackGuard",
        )) {
            include("**/$type.class", "**/$type\$*.class")
        }
    }
    from("src/reopenProbe/plugin.xml") { into("META-INF") }
}
for (mode in listOf("Disabled", "Enabled")) {
    val probeTask = "runRiderReopen$mode"
    intellijPlatformTesting.runIde.register(probeTask) {
        localPath = riderHome.map { file(it) }
        plugins {
            disablePlugin("com.redhat.devtools.lsp4ij")
            if (mode == "Disabled") disablePlugin("app.anicanon.kumikae.as3")
        }
        task {
            val report = layout.buildDirectory.dir("reports/$probeTask").get().asFile
            pluginXml.set(layout.projectDirectory.file("src/reopenProbe/plugin.xml"))
            args("rider-reopen-check", report.absolutePath, mode)
            jvmArgs("-XX:SoftRefLRUPolicyMSPerMB=0")
            timeout = Duration.ofMinutes(3)
            doFirst { report.resolve("result.txt").delete() }
            doLast { check(report.resolve("result.txt").readText().trim() == "passed") }
        }
    }
    tasks.withType<PrepareSandboxTask>().configureEach {
        if (name == "prepareSandbox_$probeTask") from(reopenProbeJar) { into("rider-reopen-probe/lib") }
    }
}
if (providers.gradleProperty("uiProbe").isPresent) {
    tasks.withType<PrepareSandboxTask>().configureEach {
        if (name.startsWith("prepareSandbox_run") && !name.startsWith("prepareSandbox_runRiderReopen")) {
            from(uiProbeJar) { into("kumikae-as3-ui-probe/lib") }
            providers.gradleProperty("gameTargetPlugin").orNull?.let { from(zipTree(it)) }
        }
    }
    tasks.withType<RunIdeTask>().matching { !it.name.startsWith("runRiderReopen") }.configureEach {
        val report = layout.buildDirectory.dir(
            when (name) {
                "runIde" -> "reports/ui"
                "runIdea" -> "reports/ui-idea"
                else -> "reports/ui-$name"
            },
        ).get().asFile
        args("kumikae-as3-ui-check", report.absolutePath)
        if (listOf(
                "KUMIKAE_COMPLETION_RETENTION_CHECK",
                "KUMIKAE_COMPLETION_RETENTION_PROBE",
                "KUMIKAE_RIDER_STARTUP_PROBE",
            )
                .any { providers.environmentVariable(it).orNull == "1" }
        ) {
            // Leak checks must collect soft caches too; this flag applies only to the probe JVM.
            jvmArgs("-XX:SoftRefLRUPolicyMSPerMB=0")
        }
        timeout =
            Duration.ofMinutes(
                if (providers.environmentVariable("KUMIKAE_GAME_RUN_PROBE").isPresent ||
                    providers.environmentVariable("KUMIKAE_COMPLETION_RETENTION_PROBE").orNull == "1"
                ) {
                    15
                } else {
                    2
                },
            )
        doFirst { report.resolve("result.txt").delete() }
        doLast {
            check(report.resolve("result.txt").takeIf { it.isFile }?.readText()?.trim() == "passed") {
                "UI probe did not pass. See build/reports/ui/result.txt and the sandbox log."
            }
        }
    }
}

// The compiler and the Godot extension, from a build of this repository's compiler (or of the checkout
// named with -Pkas3Root=...), so that a new project runs without anything else being set up. Without a
// build the plugin is made without them and looks for them on the computer.
val kas3Root = providers.gradleProperty("kas3Root").orElse(rootDir.resolve("../..").path)
tasks.processResources {
    val header = "compiler/src/token.h"
    val tokens = file(kas3Root.get()).resolve(header).takeIf { it.isFile } ?: rootDir.resolve("../../$header")
    inputs.file(tokens)
    from(tokens) {
        rename { "as3-reserved-words.txt" }
        val keyword = Regex("""^\s*X\s*\(\s*Kw\w+\s*,(.*)""")
        val spelling = Regex("""\s*"'(\w+)'"\s*\)\s*\\?\s*""")
        filter { line ->
            keyword.matchEntire(line)?.let { entry ->
                requireNotNull(spelling.matchEntire(entry.groupValues[1])) {
                    "Unrecognized AS3 keyword spelling: $line"
                }.groupValues[1]
            }
        }
    }
}
tasks.withType<PrepareSandboxTask>().configureEach {
    val root = file(kas3Root.get())
    from(rootDir.resolve("../../testing")) {
        include("*.py", "as3/**", "godot/**", "README.md")
        into("${intellijPlatform.projectName.get()}/native/testing")
    }
    from(root.resolve("compiler/build")) {
        include("kas3c", "kas3c.exe")
        into("${intellijPlatform.projectName.get()}/native")
    }
    from(root.resolve("compiler/tests/godot_project/bin")) {
        include("libkas3_godot.*", "web/libkas3_godot*.wasm", "web/kas3_worker.js", "web/kas3_worker_debug_*.js")
        into("${intellijPlatform.projectName.get()}/native")
    }
    from(root.resolve("spike/third_party/godot-ios-template/ios-with-arm64-simulator.zip")) {
        into("${intellijPlatform.projectName.get()}/native")
    }
    from(rootDir.resolve("tools")) {
        include(
            "ios-device.py",
            "ios_simulator_debug.py",
            "desktop_debug_launch.py",
            "mobile_debug_*.py",
            "mobile_debug_*.gd",
            "mobile_launch.py",
            "android_run.py",
            "game_export.py",
            "web_game.py",
            "web_debug_*.py",
            "web_debug_preview.js",
            "build-ios-simulator.sh",
            "tester_distribution.py",
            "store_*.py",
        )
        into("${intellijPlatform.projectName.get()}/native/tools")
    }
    from(rootDir.resolve("src/main/resources/projectIcon.svg")) {
        into("${intellijPlatform.projectName.get()}/native/tools")
    }
    val androidRuntime = "compiler/build-android-arm64/out/libkas3_godot.so"
    from(
        listOf(rootDir.resolve("../.."), root).map { it.resolve(androidRuntime) }.firstOrNull { it.isFile }
            ?: root.resolve(androidRuntime),
    ) {
        into("${intellijPlatform.projectName.get()}/native/android/arm64-v8a")
    }
    from(root.resolve("compiler/tests/godot_project/bin/debug")) {
        include("android/arm64-v8a/libkas3_godot.so", "ios/kas3_godot.xcframework/**")
        into("${intellijPlatform.projectName.get()}/native/debug")
    }
    // The extension for iOS, when it has been built (compiler/tests/build_ios.sh).
    from(root.resolve("compiler/tests/godot_project/bin/ios")) {
        into("${intellijPlatform.projectName.get()}/native/ios")
    }
}

// The formatter ships with Xcode. Never download a separate lint dependency.
val nativeSwiftAvailable = providers.provider {
    System.getProperty("os.name").contains("Mac") &&
        file("/usr/bin/xcrun").canExecute() && providers.exec {
            commandLine("/usr/bin/xcrun", "--find", "swift")
            isIgnoreExitValue = true
        }.result.get().exitValue == 0
}
val swiftFiles = listOf("Package.swift", "Sources", "Tests", "ProbeApp")
val lintSimulatorBridge = tasks.register<Exec>("lintSimulatorBridge") {
    workingDir("native/SimulatorBridge")
    commandLine(listOf("/usr/bin/xcrun", "swift-format", "lint", "--strict", "--recursive") + swiftFiles)
    onlyIf("installed Swift on macOS is required") { nativeSwiftAvailable.get() }
}
tasks.register<Exec>("formatSimulatorBridge") {
    workingDir("native/SimulatorBridge")
    commandLine(listOf("/usr/bin/xcrun", "swift-format", "format", "--in-place", "--recursive") + swiftFiles)
    onlyIf("installed Swift on macOS is required") { nativeSwiftAvailable.get() }
}
tasks.check { dependsOn(lintSimulatorBridge) }
tasks.buildPlugin {
    dependsOn(lintSimulatorBridge)
    // The zip records no execute bit of its own; the programs it carries need theirs to run.
    filesMatching(listOf("**/native/kas3c", "**/native/simulator-bridge")) { permissions { unix("rwxr-xr-x") } }
}

// Native Simulator helper: SwiftPM's resource bundle must travel beside its executable.
val buildSimulatorBridge = tasks.register<Exec>("buildSimulatorBridge") {
    workingDir("native/SimulatorBridge")
    commandLine("/usr/bin/xcrun", "swift", "build", "-c", "release")
    dependsOn(lintSimulatorBridge)
    onlyIf("installed Swift on macOS is required") { nativeSwiftAvailable.get() }
}
tasks.runIde {
    if (providers.environmentVariable("KUMIKAE_SIMULATOR_ENDURANCE_PROBE").orNull == "1" ||
        providers.environmentVariable("KUMIKAE_SIMULATOR_MEMORY_PROBE").orNull == "1"
    ) {
        timeout = Duration.ofMinutes(12)
    }
}
tasks.withType<PrepareSandboxTask>().configureEach {
    dependsOn(buildSimulatorBridge)
    from("native/SimulatorBridge/.build/release") {
        include("simulator-bridge", "SimulatorBridge_SimulatorBridge.bundle/**")
        into("${intellijPlatform.projectName.get()}/native")
    }
}

// One grammar: the VS Code client's, copied into the plugin's folder for the IDE's TextMate support.
tasks.withType<PrepareSandboxTask>().configureEach {
    from("../vscode") {
        include("package.json", "language-configuration.json", "syntaxes/**")
        into("${intellijPlatform.projectName.get()}/textmate/actionscript")
    }
}

// What the IDE and the language server say to each other goes to the sandbox's log: when a feature
// does not work in the editor, the log shows whether it was asked for and what came back.
tasks.withType<RunIdeTask>().configureEach {
    systemProperty("idea.log.debug.categories", "#com.intellij.platform.lsp")
    providers.gradleProperty("lspTrace").orNull?.let { environment("KUMIKAE_AS3_LSP_TRACE", it) }
}
