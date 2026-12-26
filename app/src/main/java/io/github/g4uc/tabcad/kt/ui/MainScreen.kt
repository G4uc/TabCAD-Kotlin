package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.layout.union
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsBottomHeight
import androidx.compose.foundation.layout.windowInsetsEndWidth
import androidx.compose.foundation.layout.windowInsetsStartWidth
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.FileWindow
import io.github.g4uc.tabcad.kt.Kind
import io.github.g4uc.tabcad.kt.Output
import io.github.g4uc.tabcad.kt.Part
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.ToolGroup
import io.github.g4uc.tabcad.kt.ToolTab
import io.github.g4uc.tabcad.kt.Workspace
import io.github.g4uc.tabcad.kt.scaledDensity
import java.io.File

/** Space above and below the 3D view, which is a separate Android view underneath. */
const val TOP_HEIGHT = 156
const val BOTTOM_HEIGHT = 46

/** What needs the Activity: file pickers, theme, closing with a question. */
interface Actions {
    fun open()
    fun otherPlace(window: FileWindow)
    fun cloud(window: FileWindow, name: String)
    fun addFont()
    fun pickSvg()
    fun pickPicture()
    fun save(part: Part)
    fun saveAs(part: Part)
    fun export(part: Part, output: Output, quality: Int = 1, name: String = part.name)
    fun share(part: Part, output: Output, quality: Int = 1, name: String = part.name)
    fun sharePicture(file: File)
    val settings: Settings
    fun toggleTheme()
    fun close(part: Part)
    val closing: Part?
    fun closeAnswer(answer: CloseAnswer)
}
enum class CloseAnswer { Save, Discard, Cancel }

@Composable
fun MainScreen(work: Workspace, actions: Actions, palette: Palette) {
    LocalConfiguration.current // the size of the window can change
    val density = Density(LocalContext.current.resources.scaledDensity(), LocalDensity.current.fontScale)
    // The bars have a fixed height, so very large text settings are followed only up to here.
    CompositionLocalProvider(LocalPalette provides palette, LocalDensity provides Density(density.density, density.fontScale.coerceAtMost(1.2f))) {
        val insets = WindowInsets.systemBars.union(WindowInsets.displayCutout)
        Row(Modifier.fillMaxSize()) {
            Spacer(Modifier.windowInsetsStartWidth(insets).fillMaxHeight().background(palette.panel))
            Column(Modifier.weight(1f)) {
                Spacer(Modifier.windowInsetsTopHeight(insets).fillMaxWidth().background(palette.bar))
                TopBar(work, actions)
                Ribbon(work, actions.settings, actions)
                BoxWithConstraints(Modifier.weight(1f).fillMaxWidth()) {
                    val sheet = work.sheet
                    if (sheet != null) { DrawingView(work, sheet, actions.settings); return@BoxWithConstraints }
                    work.picture?.let { PictureView(work, it, actions.settings, actions); return@BoxWithConstraints }
                    SketchOverlay(work.scene)
                    PullArrows(work)
                    MeasuredLines(work)
                    Browser(work, Modifier.padding(8.dp))
                    NavigationBar(work, actions, Modifier.align(Alignment.BottomCenter).padding(bottom = 8.dp))
                    val tool = work.scene.sketch?.tool
                    val notice = when {
                        !work.scene.holding -> work.scene.hint
                        tool in STRAIGHT -> "Steps of 45°"
                        else -> "Selecting several: ${work.scene.selection.lowercase()}"
                    }
                    if (notice.isNotEmpty()) Panel(Modifier.align(Alignment.TopCenter).padding(top = 8.dp)) {
                        Label(notice, Modifier.padding(12.dp, 8.dp), color = if (work.scene.holding) palette.accent else palette.text, bold = work.scene.holding)
                    }
                    CubeAndCommand(work, actions) // over the others, because its window can be moved
                    AskSize(work)
                    MarkingMenu(work, actions, maxWidth.value, maxHeight.value)
                }
                Timeline(work)
                Spacer(Modifier.windowInsetsBottomHeight(insets).fillMaxWidth().background(palette.panel))
            }
            Spacer(Modifier.windowInsetsEndWidth(insets).fillMaxHeight().background(palette.panel))
        }
        ParametersWindow(work)
        ExportWindow(work, actions)
        FilesWindow(work, actions)
        Questions(work, actions)
    }
}

@Composable
private fun TopBar(work: Workspace, actions: Actions) {
    val c = LocalPalette.current
    val part = work.current
    var fileMenu by remember { mutableStateOf(false) }
    var newMenu by remember { mutableStateOf(false) }
    var settingsOpen by rememberSaveable { mutableStateOf(false) }
    if (settingsOpen) SettingsWindow(actions.settings, work) { settingsOpen = false }
    Row(Modifier.fillMaxWidth().height(44.dp).background(c.bar).padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Box {
            IconButton("menu", "File", { fileMenu = true })
            MenuPopup(fileMenu, { fileMenu = false }) {
                fun item(action: () -> Unit) = { fileMenu = false; action() }
                MenuItem("New File", onClick = item(work::newFile))
                MenuItem("Open…", onClick = item(actions::open))
                MenuLine()
                MenuItem("Save", part?.canEdit == true, item { part?.let(actions::save) })
                MenuItem("Save As…", part?.canEdit == true, item { part?.let(actions::saveAs) })
                MenuItem("Export for 3D Print…", part?.busy == false && part.hasBody && work.sketch == null, item { work.exportOpen = true })
                MenuItem("Render…", Command.Render.enabled(work), item(work::openRender))
                MenuItem("Drawing…", Command.Drawing.enabled(work), item(work::openDrawing))
                MenuItem("Picture…", Command.Picture.enabled(work), item(work::openPicture))
                MenuItem("Close", part != null, item { part?.let(actions::close) })
                MenuLine()
                MenuItem("Parameters…", Command.Parameters.enabled(work), item { work.parametersOpen = true })
                MenuItem("Settings…", onClick = item { settingsOpen = true })
            }
        }
        IconButton("save", "Save", { part?.let(actions::save) }, enabled = part?.canEdit == true)
        IconButton("undo", "Undo", work::undo, enabled = Command.Undo.enabled(work))
        IconButton("redo", "Redo", work::redo, enabled = Command.Redo.enabled(work))
        Spacer(Modifier.width(8.dp))
        val tabs = rememberLazyListState()
        LaunchedEffect(part, work.parts.size) { work.parts.indexOf(part).takeIf { it >= 0 }?.let { tabs.animateScrollToItem(it) } }
        Row(Modifier.weight(1f).fillMaxHeight(), verticalAlignment = Alignment.CenterVertically) {
            LazyRow(Modifier.weight(1f, fill = false).fillMaxHeight().padding(top = 6.dp), tabs, horizontalArrangement = Arrangement.spacedBy(2.dp)) {
                itemsIndexed(work.parts, key = { _, p -> p.id }) { _, p -> Tab(p, p === part, { work.select(p) }, { actions.close(p) }) }
            }
            Box { // right after the last tab, as in a web browser; with many tabs it stays at the end of the row
                IconButton("plus", "New or open", { newMenu = true })
                MenuPopup(newMenu, { newMenu = false }) {
                    fun item(action: () -> Unit) = { newMenu = false; action() }
                    MenuItem("New File", onClick = item(work::newFile))
                    MenuItem("Open…", onClick = item(actions::open))
                    if (work.recent.isNotEmpty()) MenuLine()
                    for (r in work.recent) MenuItem(r.name, onClick = item { work.open(r.uri) })
                }
            }
        }
        IconButton(if (c.dark) "sun" else "moon", if (c.dark) "Light theme" else "Dark theme", actions::toggleTheme)
    }
}

@Composable
private fun Tab(part: Part, active: Boolean, onSelect: () -> Unit, onClose: () -> Unit) {
    val c = LocalPalette.current
    Box(Modifier.width(IntrinsicTab).fillMaxHeight()) {
        Pressable(onSelect, Modifier.fillMaxSize(), idle = if (active) c.panel else Color.Transparent) {
            Glyph("block", c.dim, c.accent, 16.dp, Modifier.align(Alignment.CenterStart).padding(start = 0.dp).then(Modifier.at(10.dp, 0.dp)))
            Label(part.name + if (part.dirty) " *" else "", Modifier.align(Alignment.CenterStart).padding(start = 32.dp, end = 38.dp), color = if (active) c.text else c.dim)
        }
        if (active) Spacer(Modifier.fillMaxWidth().height(2.dp).background(c.accent))
        IconButton("close", "Close ${part.name}", onClose, Modifier.align(Alignment.CenterEnd), size = 36.dp)
    }
}
private val IntrinsicTab = 170.dp

private const val NARROW = 56 // so that all of the ribbon fits on a screen of 1333 dp
private val OUTPUT = listOf(Command.Render, Command.Drawing, Command.Picture, Command.Print)

@Composable
private fun Ribbon(work: Workspace, settings: Settings, actions: Actions) {
    val c = LocalPalette.current
    val sketching = work.scene.sketch != null
    val sheet = work.sheet
    val studio = work.studio
    val picture = work.picture
    val special = sketching || sheet != null || studio != null || picture != null
    Box(Modifier.fillMaxWidth().height(112.dp).background(c.panel)) {
        if (!special) Row(Modifier.at(122.dp, 0.dp)) {
            for ((name, on) in listOf("SOLID" to false, "ASSEMBLE" to true)) Pressable({ work.assembling = on }, Modifier.height(28.dp), hint = "$name tab") {
                val here = work.assembling == on
                Label(name, Modifier.align(Alignment.Center).padding(horizontal = 12.dp), 12, if (here) c.accent else c.dim, bold = true)
                if (here) Spacer(Modifier.align(Alignment.BottomCenter).size(48.dp, 2.dp).background(c.accent))
            }
        } else Box(Modifier.at(12.dp, 0.dp).height(28.dp)) {
            Label(if (sheet != null) "DRAWING" else if (picture != null) "PICTURE" else if (studio != null) "RENDER" else "SKETCH", Modifier.align(Alignment.Center).padding(horizontal = 4.dp), 12, c.accent, bold = true)
            Spacer(Modifier.align(Alignment.BottomCenter).size(48.dp, 2.dp).background(c.accent))
        }
        if (sheet != null) {
            DrawingRibbon(work, sheet, actions, Modifier.padding(start = 8.dp, top = 30.dp, end = 122.dp))
            FinishButton("Finish Drawing", work::closeDrawing, Modifier.align(Alignment.CenterEnd).padding(end = 10.dp))
        } else if (picture != null) {
            PictureRibbon(work, picture, actions, Modifier.padding(start = 8.dp, top = 30.dp, end = 122.dp))
            FinishButton("Finish Picture", work::closePicture, Modifier.align(Alignment.CenterEnd).padding(end = 10.dp))
        } else if (studio != null) {
            RenderRibbon(work, studio, actions, Modifier.padding(start = 8.dp, top = 30.dp, end = 122.dp))
            FinishButton("Finish Render", work::closeRender, Modifier.align(Alignment.CenterEnd).padding(end = 10.dp))
        } else if (sketching) {
            SketchRibbon(work, settings, actions, Modifier.padding(start = 8.dp, top = 30.dp, end = 122.dp))
            FinishButton("Finish Sketch", work::finishSketch, Modifier.align(Alignment.CenterEnd).padding(end = 10.dp))
        } else {
            Box(Modifier.at(8.dp, 30.dp)) {
                var open by remember { mutableStateOf(false) }
                Pressable({ open = true }, Modifier.size(104.dp, 60.dp), idle = c.raised, border = c.line) {
                    Row(verticalAlignment = Alignment.CenterVertically) { Label(if (work.assembling) "ASSEMBLE" else "DESIGN", size = if (work.assembling) 13 else 14, bold = true); Glyph("down", c.dim, c.dim, 18.dp) }
                }
                MenuPopup(open, { open = false }) {
                    MenuItem("Design") { open = false; work.assembling = false }
                    MenuItem("Assemble") { open = false; work.assembling = true }
                    MenuLine()
                    for (t in OUTPUT) MenuItem(t.title, t.enabled(work)) { open = false; t.run(work, actions) }
                }
            }
            Row(Modifier.padding(start = 122.dp, top = 30.dp).horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) {
                Sections(if (work.assembling) ToolTab.Assemble else ToolTab.Solid, work, settings, actions)
            }
        }
        Spacer(Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(1.dp).background(c.line))
    }
}

/** The sections of the toolbar with what the user wants to see of them; the rest of each is in a menu at its end. */
@Composable
fun Sections(tab: ToolTab, work: Workspace, settings: Settings, actions: Actions) {
    var first = true
    for (section in ToolGroup.entries) {
        val tools = settings.tools[section] ?: section.first
        if (section.tab == tab && (tools.shown.isNotEmpty() || tools.more.isNotEmpty())) key(section) { // an empty one stands in other sections
            if (!first) Divider()
            first = false
            Group(section.title) {
                if (section.small) SmallTools(tools.shown, work, actions) else for (t in tools.shown) Tool(t, work, actions, if (tab == ToolTab.Sketch) 48 else if (tab == ToolTab.Assemble) 62 else NARROW, t.brief)
                if (tools.more.isNotEmpty()) Box {
                    var open by remember { mutableStateOf(false) }
                    val lit = tools.more.any { it.lit(work) }
                    Pressable({ open = true }, Modifier.size(28.dp, 60.dp), lit = lit, hint = "More of ${section.title}", border = if (lit) LocalPalette.current.accent else Color.Transparent) {
                        Glyph("down", LocalPalette.current.text, LocalPalette.current.accent, 18.dp)
                    }
                    MenuPopup(open, { open = false }) { for (t in tools.more) PictureItem(t.title, t.enabled(work), t.glyph) { open = false; t.run(work, actions) } }
                }
            }
        }
    }
}

@Composable
fun Tool(command: Command, work: Workspace, actions: Actions, width: Int, title: String = command.title) =
    RibbonTool(command.glyph, title, { command.run(work, actions) }, command.enabled(work), command.lit(work), width.dp)

@Composable
fun Group(title: String, tools: @Composable () -> Unit) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        Row(horizontalArrangement = Arrangement.spacedBy(2.dp)) { tools() }
        Label(title, Modifier.padding(top = 2.dp), 11, LocalPalette.current.dim)
    }
}

@Composable
private fun BoxScope.CubeAndCommand(work: Workspace, actions: Actions) {
    val settings = actions.settings
    val scene = work.scene
    val place = remember { WindowPlace(settings) }
    val studio = work.studio
    val wide = LocalConfiguration.current.screenWidthDp >= 600 // not on a phone
    val tall = wide && scene.sketch == null && !work.measuring && work.form?.kind.let { it == Kind.Move || it == Kind.Insert || it == Kind.Rectangular || it == Kind.Svg || it == Kind.Joint || it == Kind.AsBuilt } && !place.moved // it needs the whole height, so the cube goes beside it
    Box(Modifier.align(Alignment.TopEnd).padding(top = 8.dp, end = if (tall) 302.dp else 8.dp).size(124.dp).pointerInput(Unit) {}) {
        ViewCube(scene, Modifier.align(Alignment.Center))
        IconButton("home", "Home view", scene::fit, size = 32.dp)
    }
    SideWindow(place, if (tall) 8.dp else 140.dp) {
        if (scene.sketch != null) SketchPalette(work, actions, Modifier.aboveKeyboard())
        else if (work.sectioning) SectionWindow(work, Modifier.aboveKeyboard())
        else if (studio != null) RenderWindow(work, studio, settings, Modifier.aboveKeyboard())
        else if (work.measuring) MeasureWindow(work, Modifier)
        else if (work.bench != null) work.bench?.let { BenchWindow(work, it, actions, Modifier.aboveKeyboard()) }
        else if (work.form != null) CommandWindow(work, Modifier.aboveKeyboard())
    }
}

@Composable
private fun NavigationBar(work: Workspace, actions: Actions, modifier: Modifier) {
    val scene = work.scene
    Panel(modifier) {
        Row(Modifier.padding(horizontal = 4.dp, vertical = 2.dp)) {
            IconButton("fit", "Fit", scene::fit)
            IconButton("plus", "Zoom in", { scene.zoom(1.3f) })
            IconButton("minus", "Zoom out", { scene.zoom(1 / 1.3f) })
            IconButton("grid", "Grid", scene::toggleGrid, enabled = work.studio == null, lit = scene.gridVisible)
            IconButton("section", "Section view", { Command.Section.run(work, actions) }, enabled = Command.Section.enabled(work), lit = work.current?.section != null)
            if (actions.settings.menuButton) IconButton("wheel", "Commands", scene::openMenu)
        }
    }
}

@Composable
private fun Questions(work: Workspace, actions: Actions) {
    actions.closing?.let { part ->
        MessageBox("Save changes to ${part.name}?", { actions.closeAnswer(CloseAnswer.Cancel) }) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                DialogButton("Save", { actions.closeAnswer(CloseAnswer.Save) }, primary = true)
                DialogButton("Don't save", { actions.closeAnswer(CloseAnswer.Discard) })
                DialogButton("Cancel", { actions.closeAnswer(CloseAnswer.Cancel) })
            }
        }
    }
    work.reopen?.let { answer ->
        MessageBox("TabCAD did not finish opening your last parts. Starting without them loses changes that were not saved.", {}) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                DialogButton("Try again", { answer.complete(true) }, primary = true)
                DialogButton("Start without them", { answer.complete(false) })
            }
        }
    }
    work.problem?.let { MessageBox(it, { work.problem = null }) { DialogButton("OK", { work.problem = null }, primary = true) } }
}

/** A resting finger keeps the next point of these in steps of 45° from the one before. */
private val STRAIGHT = listOf(Command.Line, Command.Centerline, Command.Rectangle, Command.Arc, Command.Polygon, Command.Ellipse, Command.Spline, Command.Slot).map { it.tool }
