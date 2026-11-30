package app.anicanon.kumikae.as3.language

import org.junit.jupiter.api.Test
import java.nio.file.Path
import javax.xml.parsers.DocumentBuilderFactory
import kotlin.test.assertEquals
import kotlin.test.assertFalse

class LspDescriptorTest {
    private fun descriptor(path: String, source: String = "main") =
        DocumentBuilderFactory.newInstance().newDocumentBuilder()
            .parse(Path.of("src", source, "resources", path).toFile())

    @Test fun `base descriptor loads without either language client`() {
        val root = descriptor("META-INF/plugin.xml")
        val entries = root.getElementsByTagName("depends")
        val dependencies = (0 until entries.length).map { entries.item(it) as org.w3c.dom.Element }
        assertFalse(dependencies.any { it.textContent == "com.redhat.devtools.lsp4ij" })
        assertFalse(dependencies.any { it.textContent == "com.intellij.modules.lsp" })
        assertEquals(0, root.getElementsByTagName("platform.lsp.integrationProvider").length)
        assertEquals(0, root.getElementsByTagName("gotoDeclarationHandler").length)
        val rider = dependencies.single { it.textContent == "com.intellij.modules.rider" }
        assertEquals("true", rider.getAttribute("optional"))
        assertEquals(
            1,
            descriptor("META-INF/" + rider.getAttribute("config-file"))
                .getElementsByTagName("platform.lsp.integrationProvider").length,
        )
    }

    @Test fun `only the IDEA adapter can load LSP4IJ classes`() {
        val module = descriptor("META-INF/plugin.xml").getElementsByTagName("module").item(0) as org.w3c.dom.Element
        assertEquals("kumikae.as3.lsp4ij", module.getAttribute("name"))
        assertEquals("", module.getAttribute("loading"))
        val adapter = descriptor(module.getAttribute("name") + ".xml", "ideaAdapter")
        val entries = adapter.getElementsByTagName("plugin")
        val dependencies = (0 until entries.length).map { (entries.item(it) as org.w3c.dom.Element).getAttribute("id") }
        assertEquals(setOf("com.intellij.modules.idea", "com.redhat.devtools.lsp4ij"), dependencies.toSet())
        assertEquals(1, adapter.getElementsByTagName("languageMapping").length)
        assertEquals(1, adapter.getElementsByTagName("codeInsight.parameterInfo").length)
        assertEquals(1, adapter.getElementsByTagName("lang.psiStructureViewFactory").length)
    }
}
