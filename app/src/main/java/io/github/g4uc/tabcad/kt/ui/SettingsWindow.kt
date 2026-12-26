package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.ToolGroup
import io.github.g4uc.tabcad.kt.Tools
import io.github.g4uc.tabcad.kt.Workspace
import io.github.g4uc.tabcad.kt.byName

@Composable
fun SettingsWindow(settings: Settings, work: Workspace, onClose: () -> Unit) {
    val c = LocalPalette.current
    val shape = RoundedCornerShape(6.dp)
    ScaledDialog(onClose) {
        Column(Modifier.widthIn(max = 520.dp).background(c.panel, shape).border(1.dp, c.line, shape)) {
            Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 18.dp, end = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Label("Settings", Modifier.weight(1f), 17, bold = true)
                IconButton("close", "Close settings", onClose)
            }
            MenuLine()
            Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()).padding(start = 18.dp, end = 18.dp, bottom = 18.dp)) {
                Title("DISPLAY")
                Switcher("Theme", listOf("" to "System", "light" to "Light", "dark" to "Dark"), settings.theme) { settings.theme = it }
                Switch("High contrast", "Strong colours and thicker lines", settings.contrast) { settings.contrast = it }
                Switch("Infinite grid", "The grid has no border and follows the zoom", settings.endlessGrid) { settings.endlessGrid = it }
                Title("FILES")
                Switcher("Autosave after", Settings.AUTOSAVE_MINUTES.map { it to if (it == 0) "Off" else "$it min" }, settings.autosave) { settings.autosave = it; work.autosaveChanged() }
                Label("Saves changes to the part's file. Parts that have no file yet are kept by the automatic backup.", Modifier.padding(top = 4.dp), 12, c.dim, lines = 3)
                Title("INPUT")
                Switch("Pen mode", "On: the pen draws and its button opens the menu, fingers move the view and select only faces. Off: one finger draws in sketches, two move the view, and the menu has its own button at the bottom.", settings.penMode) { settings.penMode = it }
                Label("Pen in use: ${settings.pen?.about ?: "none yet"}", Modifier.padding(bottom = 4.dp), 12, c.dim, lines = 2)
                Switcher("Pen hand", listOf(false to "Right", true to "Left"), settings.leftHanded) { settings.leftHanded = it }
                Label(if (settings.leftHanded) "To select several with the pen, hold a finger on the screen to the right of it." else "To select several with the pen, hold a finger on the screen to the left of it.", Modifier.padding(top = 4.dp), 12, c.dim, lines = 2)
                Title("TOOLBAR")
                ToolbarEditor(settings)
                Title("MENU")
                var sketch by remember { mutableStateOf(false) }
                Switcher("Menu for", listOf(false to "Solid", true to "Sketch"), sketch) { sketch = it }
                Label("Tap a place to choose its command.", size = 12, color = c.dim)
                val menu = if (sketch) settings.sketchMenu else settings.menu
                val first = if (sketch) Settings.DEFAULT_SKETCH_MENU else Settings.DEFAULT_MENU
                fun change(to: List<Command>) { if (sketch) settings.sketchMenu = to else settings.menu = to }
                key(sketch) { MenuEditor(menu, Command.entries.filter { it.fits(sketch) && it != Command.Centerline }.byName(), ::change) }
                DialogButton("Reset menu", { change(first) }, Modifier.align(Alignment.End), enabled = menu != first)
                val context = LocalContext.current
                val version = remember { runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull().orEmpty() }
                Spacer(Modifier.fillMaxWidth().padding(top = 18.dp).height(1.dp).background(c.line))
                Label("TabCAD, version $version", Modifier.padding(top = 10.dp).align(Alignment.CenterHorizontally), 12, c.dim)
            }
        }
    }
}

@Composable
private fun Title(text: String) = Label(text, Modifier.padding(top = 18.dp, bottom = 4.dp), 11, LocalPalette.current.accent, bold = true)

@Composable
private fun Switch(name: String, about: String, on: Boolean, onChange: (Boolean) -> Unit) {
    val c = LocalPalette.current
    Pressable({ onChange(!on) }, Modifier.fillMaxWidth().heightIn(min = 52.dp)) {
        Row(Modifier.fillMaxWidth().padding(vertical = 6.dp).semantics { contentDescription = "$name ${if (on) "on" else "off"}" }, verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f).padding(end = 16.dp)) {
                Label(name, size = 14)
                Label(about, size = 12, color = c.dim, lines = 3)
            }
            Box(Modifier.size(44.dp, 24.dp).background(if (on) c.accent else c.raised, CircleShape).border(1.dp, if (on) c.accent else c.dim, CircleShape)) {
                Spacer(Modifier.align(Alignment.CenterStart).offset(if (on) 23.dp else 3.dp).size(18.dp).background(if (on) c.onAccent else c.dim, CircleShape))
            }
        }
    }
}

@Composable
internal fun <T> Switcher(name: String, options: List<Pair<T, String>>, now: T, onChange: (T) -> Unit) {
    val c = LocalPalette.current
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Label(name, Modifier.weight(1f), 14)
        Row(Modifier.background(c.raised, Rounded).border(1.dp, c.line, Rounded)) {
            for ((value, text) in options) {
                val lit = value == now
                Pressable({ onChange(value) }, Modifier.widthIn(min = 48.dp).height(36.dp), idle = if (lit) c.accent else c.raised) {
                    Label(text, Modifier.padding(horizontal = 9.dp), color = if (lit) c.onAccent else c.text, bold = lit)
                }
            }
        }
    }
}

/** What stands in the toolbar, section by section, and what is in the menu at the end of each. */
@Composable
private fun ToolbarEditor(settings: Settings) {
    val c = LocalPalette.current
    var sketch by remember { mutableStateOf(false) }
    var opened by remember { mutableStateOf<ToolGroup?>(null) }
    Switcher("Toolbar for", listOf(false to "Solid", true to "Sketch"), sketch) { sketch = it; opened = null }
    Label("Choose which tools each section shows. The others are in a menu at its end.", size = 12, color = c.dim, lines = 2)
    for (section in ToolGroup.entries) if (section.sketch == sketch) key(section) {
        val tools = settings.tools[section] ?: section.first
        fun change(to: Tools) { settings.tools = settings.tools + (section to to) }
        val open = opened == section
        Pressable({ opened = if (open) null else section }, Modifier.fillMaxWidth().padding(top = 6.dp).height(42.dp), idle = c.raised, border = c.line, hint = "Tools of ${section.title}") {
            Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically) {
                Label(section.title, Modifier.weight(1f), 13, bold = true)
                Label(if (tools.more.isEmpty()) "all shown" else "${tools.shown.size} shown, ${tools.more.size} in the menu", size = 12, color = c.dim)
                Glyph(if (open) "up" else "down", c.dim, c.dim, 18.dp, Modifier.padding(start = 8.dp))
            }
        }
        if (open) {
            for ((i, t) in (tools.shown + tools.more).withIndex()) key(t) {
                val on = i < tools.shown.size
                if (i == tools.shown.size) Label("In the menu", Modifier.padding(start = 12.dp, top = 8.dp, bottom = 2.dp), 12, c.accent)
                Row(Modifier.fillMaxWidth().height(42.dp).padding(start = 12.dp), verticalAlignment = Alignment.CenterVertically) {
                    Glyph(t.glyph, if (on) c.text else c.dim, if (on) c.accent else c.dim, 24.dp)
                    Label(t.title, Modifier.weight(1f).padding(start = 12.dp), 14, if (on) c.text else c.dim)
                    if (on) IconButton("up", "Move ${t.title} up", { change(tools.moved(t, false)) }, enabled = i > 0)
                    if (on) IconButton("down", "Move ${t.title} down", { change(tools.moved(t, true)) }, enabled = i < tools.shown.size - 1)
                    Pressable({ change(tools.switched(t)) }, Modifier.width(86.dp).height(34.dp), idle = c.raised, border = c.line, hint = if (on) "Put ${t.title} into the menu" else "Show ${t.title}") { Label(if (on) "To menu" else "Show", size = 12) }
                }
            }
            DialogButton("Reset ${section.title}", { change(section.first) }, Modifier.padding(top = 4.dp), enabled = tools != section.first)
        }
    }
}

/** The marking menu as it will look, every place can be tapped. */
@Composable
private fun MenuEditor(menu: List<Command>, options: List<Command>, onChange: (List<Command>) -> Unit) {
    val c = LocalPalette.current
    var choosing by remember { mutableStateOf(-1) }
    Box(Modifier.fillMaxWidth().height(190.dp), Alignment.Center) {
        Spacer(Modifier.size(28.dp).border(2.dp, c.accent, CircleShape))
        menu.forEachIndexed { i, command ->
            val (x, y) = MENU_PLACES[i]
            Box(Modifier.offset(x.dp, y.dp)) {
                Pressable({ choosing = i }, Modifier.size(96.dp, 40.dp), idle = c.raised, border = if (command == Command.None) c.off else c.line, lit = choosing == i) {
                    Label(command.title, color = if (command == Command.None) c.off else c.text)
                }
                MenuPopup(choosing == i, { choosing = -1 }) {
                    for (option in options) PictureItem(option.title, true, option.glyph.ifEmpty { null }) {
                        onChange(menu.toMutableList().also { it[i] = option })
                        choosing = -1
                    }
                }
            }
        }
    }
}
