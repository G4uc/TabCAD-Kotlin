package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.isSystemInDarkTheme
import android.content.Intent
import android.net.Uri
import io.github.g4uc.tabcad.kt.HomeIcon
import androidx.compose.ui.res.painterResource
import androidx.compose.foundation.layout.requiredSize
import androidx.compose.foundation.Image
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
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import io.github.g4uc.tabcad.kt.Accent
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.InputChoice
import io.github.g4uc.tabcad.kt.Look
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.Strong
import io.github.g4uc.tabcad.kt.ToolGroup
import io.github.g4uc.tabcad.kt.ToolTab
import io.github.g4uc.tabcad.kt.Tools
import io.github.g4uc.tabcad.kt.Updates
import io.github.g4uc.tabcad.kt.Workspace
import io.github.g4uc.tabcad.kt.byName
import io.github.g4uc.tabcad.kt.trace
import java.net.ConnectException
import java.net.UnknownHostException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private enum class Page(val title: String) { General("General"), Theme("Theme"), Input("Input"), Toolbar("Toolbar") }

/** What was changed on the pages Theme, Input and Toolbar counts only after its button is pressed. */
@Composable
fun SettingsWindow(settings: Settings, work: Workspace, onClose: () -> Unit) {
    val c = LocalPalette.current
    val shape = RoundedCornerShape(6.dp)
    val before = remember { settings.look }
    var page by rememberSaveable { mutableStateOf(Page.General) }
    var look by remember(settings.look) { mutableStateOf(settings.look) }
    var input by remember(settings.input) { mutableStateOf(settings.input) }
    var tools by remember(settings.tools) { mutableStateOf(settings.tools) }
    var leaving by remember { mutableStateOf(false) }
    val dark = if (look.theme.isEmpty()) isSystemInDarkTheme() else look.theme == "dark"
    // Also the colours of the style that is not shown now have to be fine before they are kept
    val problem = (if (look.contrast) look.strong(dark).problem(dark) else null)
        ?: listOf(true, false).firstNotNullOfOrNull { d -> look.strong(d).takeIf { it != settings.look.strong(d) }?.problem(d)?.let { "High contrast, ${if (d) "Black" else "White"}: $it" } }
    val changed = listOfNotNull(Page.Theme.takeIf { look != settings.look }, Page.Input.takeIf { input != settings.input }, Page.Toolbar.takeIf { tools != settings.tools })
    fun close() { if (changed.isEmpty()) onClose() else leaving = true }
    ScaledDialog(::close, DialogProperties(usePlatformDefaultWidth = false)) {
        Column(Modifier.padding(12.dp).widthIn(max = 600.dp).heightIn(max = 720.dp).background(c.panel, shape).border(1.dp, c.line, shape)) {
            Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 18.dp, end = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Label("Settings", Modifier.weight(1f), 17, bold = true)
                IconButton("close", "Close settings", ::close)
            }
            Row(Modifier.fillMaxWidth().padding(horizontal = 10.dp)) {
                for (p in Page.entries) Pressable({ page = p; leaving = false }, Modifier.weight(1f).height(40.dp), hint = "${p.title} settings") {
                    Label(if (p in changed) "${p.title} *" else p.title, size = 14, color = if (p == page) c.accent else c.text, bold = p == page)
                    if (p == page) Spacer(Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(3.dp).background(c.accent))
                }
            }
            Spacer(Modifier.fillMaxWidth().height(1.dp).background(c.line))
            key(page) {
                val scroll = rememberScrollState()
                Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(scroll).padding(start = 18.dp, end = 18.dp, top = 6.dp, bottom = 18.dp)) {
                    when (page) {
                        Page.General -> General(settings, work)
                        Page.Theme -> ThemePage(look, dark) { look = it }
                        Page.Input -> InputPage(settings, input) { input = it }
                        Page.Toolbar -> ToolbarPage(tools, scroll) { tools = it }
                    }
                }
            }
            if (leaving) Bar("Some changes were not saved") {
                DialogButton("Discard", onClose)
                DialogButton("Save", { if (look != settings.look) settings.look = look; settings.input = input; settings.tools = tools; onClose() }, primary = true, enabled = problem == null)
            } else when (page) {
                Page.General -> Unit
                // The first press gives up what is not applied yet, the next one also what this window has applied: a size that is too large can be taken back
                Page.Theme -> Bar(problem ?: "", problem != null) {
                    DialogButton("Revert", { if (look != settings.look) look = settings.look else settings.look = before }, enabled = look != settings.look || settings.look != before)
                    DialogButton("Apply", { settings.look = look }, primary = true, enabled = look != settings.look && problem == null)
                }
                Page.Input -> Bar("") {
                    DialogButton("Revert", { input = settings.input }, enabled = Page.Input in changed)
                    DialogButton("Apply", { settings.input = input }, primary = true, enabled = Page.Input in changed)
                }
                Page.Toolbar -> Bar("") {
                    DialogButton("Revert", { tools = settings.tools }, enabled = Page.Toolbar in changed)
                    DialogButton("Save Changes", { settings.tools = tools }, primary = true, enabled = Page.Toolbar in changed)
                }
            }
        }
    }
}

@Composable
private fun Bar(text: String, wrong: Boolean = false, buttons: @Composable () -> Unit) {
    val c = LocalPalette.current
    Spacer(Modifier.fillMaxWidth().height(1.dp).background(c.line))
    Row(Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 10.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
        Label(text, Modifier.weight(1f), 13, if (wrong) c.warning else c.text, lines = 3)
        buttons()
    }
}

@Composable
private fun General(settings: Settings, work: Workspace) {
    val c = LocalPalette.current
    Title("FILES")
    Switcher("Autosave after", Settings.AUTOSAVE_MINUTES.map { it to if (it == 0) "Off" else "$it min" }, settings.autosave) { settings.autosave = it; work.autosaveChanged() }
    Label("Saves changes to the part's file. Parts that have no file yet are kept by the automatic backup.", Modifier.padding(top = 4.dp), 12, c.dim, lines = 3)
    val context = LocalContext.current
    val version = remember { runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull().orEmpty() }
    Title("ABOUT")
    Label("TabCAD, version $version", Modifier.padding(top = 4.dp), 13)
    UpdateRow(version)
}

@Composable
private fun UpdateRow(version: String) {
    val c = LocalPalette.current
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var busy by remember { mutableStateOf(false) }
    var newer by remember { mutableStateOf(false) }
    var text by remember { mutableStateOf("Asks GitHub for the newest version. Only this needs the internet.") }
    Row(Modifier.fillMaxWidth().padding(top = 8.dp), Arrangement.spacedBy(12.dp), Alignment.CenterVertically) {
        DialogButton(if (busy) "Checking…" else "Check for Updates", {
            busy = true
            scope.launch {
                val found = withContext(Dispatchers.IO) { runCatching { Updates.newest() } }
                busy = false
                newer = found.getOrNull()?.let { Updates.isNewer(it, version) } == true
                text = found.fold({ if (newer) "Version $it is out." else "This is the newest version." }, { if (it is UnknownHostException || it is ConnectException) "No internet connection." else "GitHub does not answer. Try it later." })
                trace("updates $text")
            }
        }, enabled = !busy)
        if (newer) DialogButton("Open the Page", { runCatching { context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(Updates.PAGE))) }.onFailure { text = "There is no browser here. The page is ${Updates.PAGE}" } }, primary = true)
        Label(text, Modifier.weight(1f), 12, if (newer) c.accent else c.dim, lines = 3)
    }
}

private const val STRONG = "contrast" // a choice of the window only, it is stored apart from the theme

@Composable
private fun ThemePage(look: Look, dark: Boolean, onChange: (Look) -> Unit) {
    val c = LocalPalette.current
    Title("STYLE")
    Switcher("Theme", listOf("" to "System", "light" to "Light", "dark" to "Dark", STRONG to "High contrast"), if (look.contrast) STRONG else look.theme) {
        onChange(if (it != STRONG) look.copy(theme = it, contrast = false) else if (look.contrast) look else look.copy(theme = "dark", contrast = true)) // black at first
    }
    if (look.contrast) {
        Switcher("Contrast style", listOf("dark" to "Black", "light" to "White", "" to "Like the system"), look.theme) { onChange(look.copy(theme = it)) }
        Label("Strong colours and thicker lines. Black is really black, which suits OLED displays.", size = 12, color = c.dim, lines = 2)
        OwnColors(look.strong(dark), dark) { onChange(look.with(it, dark)) }
    } else {
        Swatches("Secondary colour", look.ownAccent ?: look.accent.view, look.ownAccent == null) { rgb, preset -> onChange(if (preset != null) look.copy(accent = preset, ownAccent = null) else look.copy(ownAccent = rgb)) }
        Label("For what is selected or switched on. What cannot be done always gets another colour.", size = 12, color = c.dim, lines = 2)
    }
    Sample(paletteFor(dark, look))
    Switch("Infinite grid", "The grid has no border and follows the zoom", look.endlessGrid) { onChange(look.copy(endlessGrid = it)) }

    Title("SIZE")
    val screen = LocalConfiguration.current
    val usual = Math.round(Look.usualScale(screen) * 20) * 5
    val most = Math.round(Look.largestScale(screen) * 100) / 5 * 5
    val least = Math.round(Look.SMALLEST * 100)
    val now = if (look.scale > 0) Math.round(look.scale * 100) else usual
    fun size(percent: Int) = onChange(look.copy(scale = percent.coerceIn(least, most) / 100f))
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), Arrangement.spacedBy(6.dp), Alignment.CenterVertically) {
        Label("Interface scale", Modifier.weight(1f), 14)
        IconButton("minus", "Smaller interface", { size(now - 5) }, enabled = now > least)
        Label(if (look.scale > 0) "$now %" else "Automatic", Modifier.width(78.dp), 14, bold = true, align = TextAlign.Center)
        IconButton("plus", "Larger interface", { size(now + 5) }, enabled = now < most)
        DialogButton("Automatic", { onChange(look.copy(scale = 0f)) }, enabled = look.scale > 0)
    }
    Label("Icons, texts, windows and bars. The part itself keeps its size. If it gets too large, press Revert.", size = 12, color = c.dim, lines = 2)

    Title("ICON")
    Swatches("Icon on the home screen", look.icon, Accent.entries.any { it.view == look.icon }) { rgb, _ -> onChange(look.copy(icon = rgb)) }
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), Arrangement.spacedBy(12.dp), Alignment.CenterVertically) {
        val icon = HomeIcon.of(look.icon)
        Box(Modifier.size(72.dp).background(Color(0xFF0B1018), RoundedCornerShape(18.dp)), Alignment.Center) { Image(painterResource(icon.picture), "Icon ${icon.name}", Modifier.requiredSize(104.dp)) }
        Label("Android only allows icons that come with the app, so it gets the nearest one of 25. Your part stays open when it changes.", Modifier.weight(1f), 12, c.dim, lines = 4)
    }
    Label("Some home screens then need the icon to be put there again.", size = 12, color = c.dim, lines = 2)
}

/** Colours to choose from, and one of the user's own from the wheel or its hex code; [onChange] gets the preset too when it is one. */
@Composable
private fun Swatches(name: String, now: Int, isPreset: Boolean, onChange: (Int, Accent?) -> Unit) {
    val c = LocalPalette.current
    var mixing by remember { mutableStateOf(false) }
    val preset = if (isPreset) Accent.entries.firstOrNull { it.view == now } else null
    Row(Modifier.fillMaxWidth().padding(top = 6.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
        Label(name, Modifier.weight(1f), 14)
        Label(preset?.name ?: "#%06X".format(now), size = 13, color = c.dim)
        Pressable({ mixing = !mixing }, Modifier.height(36.dp), lit = mixing || preset == null, border = c.line, hint = "$name own") {
            Row(Modifier.padding(horizontal = 10.dp), Arrangement.spacedBy(6.dp), Alignment.CenterVertically) {
                Spacer(Modifier.size(18.dp).background(solid(now), CircleShape).border(1.dp, c.text, CircleShape))
                Label("Own colour")
            }
        }
    }
    Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), Arrangement.SpaceBetween) {
        for (a in Accent.entries) Pressable({ mixing = false; onChange(a.view, a) }, Modifier.size(44.dp), lit = a == preset, hint = "$name ${a.name}") {
            Spacer(Modifier.size(28.dp).background(solid(a.view), CircleShape).border(if (a == preset) 3.dp else 1.dp, if (a == preset) c.text else c.line, CircleShape))
        }
    }
    if (mixing) ColorMixer(now, true) { onChange(it, null) }
}

/** The four colours that High contrast is made of */
@Composable
private fun OwnColors(own: Strong, dark: Boolean, onChange: (Strong) -> Unit) {
    val c = LocalPalette.current
    var mixing by remember(dark) { mutableStateOf(-1) }
    Label("Own colours for the ${if (dark) "dark" else "light"} style", Modifier.padding(top = 6.dp), 14)
    val kinds = listOf(Triple("Background", own.backOf(dark), own.back), Triple("Lines and text", own.inkOf(dark), own.ink), Triple("Selected", own.accentOf(dark), own.accent), Triple("Error", own.errorOf(dark), own.error))
    fun with(i: Int, rgb: Int?) = when (i) { 0 -> own.copy(back = rgb); 1 -> own.copy(ink = rgb); 2 -> own.copy(accent = rgb); else -> own.copy(error = rgb) }
    Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), Arrangement.spacedBy(6.dp)) {
        kinds.forEachIndexed { i, (name, shown, _) ->
            Pressable({ mixing = if (mixing == i) -1 else i }, Modifier.weight(1f).height(58.dp), lit = mixing == i, border = c.line, hint = "$name colour") {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Spacer(Modifier.size(24.dp).background(solid(shown), CircleShape).border(1.dp, c.text, CircleShape))
                    Label(name, Modifier.padding(top = 4.dp), 12)
                }
            }
        }
    }
    if (mixing >= 0) key(mixing) {
        ColorMixer(kinds[mixing].second, true) { onChange(with(mixing, it)) }
        DialogButton("Usual colour", { onChange(with(mixing, null)) }, enabled = kinds[mixing].third != null)
    }
}

/** What an ordinary, a selected and a wrong line will look like */
@Composable
private fun Sample(p: Palette) {
    Row(Modifier.fillMaxWidth().padding(vertical = 8.dp).background(p.panel, Rounded).border(1.dp, p.line, Rounded).padding(12.dp), Arrangement.spacedBy(14.dp), Alignment.CenterVertically) {
        for ((name, color, halo) in listOf(Triple("Line", p.text, null), Triple("Selected", p.selected, p.halo), Triple("Error", p.warning, null))) Column(Modifier.weight(1f), horizontalAlignment = Alignment.CenterHorizontally) {
            Box(Modifier.fillMaxWidth().height(12.dp).background(halo ?: Color.Transparent, CircleShape), Alignment.Center) { Spacer(Modifier.fillMaxWidth().padding(horizontal = 3.dp).height(if (name == "Line") 2.dp else 4.dp).background(color)) }
            Label(name, Modifier.padding(top = 4.dp), 12, p.text)
        }
        Box(Modifier.size(84.dp, 32.dp).background(p.accent, Rounded), Alignment.Center) { Label("Button", color = p.onAccent) }
    }
}

@Composable
private fun InputPage(settings: Settings, input: InputChoice, onChange: (InputChoice) -> Unit) {
    val c = LocalPalette.current
    Title("PEN")
    Switch("Pen mode", "On: the pen draws and its button opens the menu, fingers move the view and select only faces. Off: one finger draws in sketches, two move the view, and the menu has its own button at the bottom.", input.penMode) { onChange(input.copy(penMode = it)) }
    Label("Pen in use: ${settings.pen?.about ?: "none yet"}", Modifier.padding(bottom = 4.dp), 12, c.dim, lines = 2)
    Switcher("Pen hand", listOf(false to "Right", true to "Left"), input.leftHanded) { onChange(input.copy(leftHanded = it)) }
    Label("To select several with the pen, hold a finger on the screen to the ${if (input.leftHanded) "right" else "left"} of it.", Modifier.padding(top = 4.dp), 12, c.dim, lines = 2)
    Title("MENU")
    var sketch by remember { mutableStateOf(false) }
    Switcher("Menu for", listOf(false to "Solid", true to "Sketch"), sketch) { sketch = it }
    Label("Tap a place to choose its command.", size = 12, color = c.dim)
    val menu = if (sketch) input.sketchMenu else input.menu
    val first = if (sketch) Settings.DEFAULT_SKETCH_MENU else Settings.DEFAULT_MENU
    fun change(to: List<Command>) = onChange(if (sketch) input.copy(sketchMenu = to) else input.copy(menu = to))
    key(sketch) { MenuEditor(menu, Command.entries.filter { it.fits(sketch) && it != Command.Centerline }.byName(), ::change) }
    Box(Modifier.fillMaxWidth()) { DialogButton("Reset menu", { change(first) }, Modifier.align(Alignment.CenterEnd), enabled = menu != first) }
}

@Composable
private fun ToolbarPage(tools: Map<ToolGroup, Tools>, scroll: ScrollState, onChange: (Map<ToolGroup, Tools>) -> Unit) {
    var tab by remember { mutableStateOf(ToolTab.Solid) }
    Switcher("Toolbar for", ToolTab.entries.map { it to it.title }, tab) { tab = it }
    key(tab) { ToolbarEditor(tools, tab, scroll, onChange) }
    val usual = ToolGroup.entries.filter { it.tab == tab }.associateWith { it.first }
    Box(Modifier.fillMaxWidth().padding(top = 8.dp)) { DialogButton("Reset toolbar", { onChange(tools + usual) }, Modifier.align(Alignment.CenterEnd), enabled = (tools + usual) != tools) }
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
