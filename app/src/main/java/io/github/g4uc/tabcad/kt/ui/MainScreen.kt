package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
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
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.layout.union
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsBottomHeight
import androidx.compose.foundation.layout.windowInsetsEndWidth
import androidx.compose.foundation.layout.windowInsetsStartWidth
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Part
import io.github.g4uc.tabcad.kt.Workspace

/** Space above and below the 3D view, which is a separate Android view underneath. */
const val TOP_HEIGHT = 156
const val BOTTOM_HEIGHT = 46

/** What needs the Activity: file pickers, theme, closing with a question. */
interface Actions {
    fun open()
    fun save(part: Part)
    fun saveAs(part: Part)
    fun exportStl(part: Part)
    fun toggleTheme()
    fun close(part: Part)
    val closing: Part?
    fun closeAnswer(answer: CloseAnswer)
}
enum class CloseAnswer { Save, Discard, Cancel }

@Composable
fun MainScreen(work: Workspace, actions: Actions, palette: Palette) {
    val density = LocalDensity.current
    // The bars have a fixed height, so very large text settings are followed only up to here.
    CompositionLocalProvider(LocalPalette provides palette, LocalDensity provides Density(density.density, density.fontScale.coerceAtMost(1.2f))) {
        val insets = WindowInsets.systemBars.union(WindowInsets.displayCutout)
        Row(Modifier.fillMaxSize()) {
            Spacer(Modifier.windowInsetsStartWidth(insets).fillMaxHeight().background(palette.panel))
            Column(Modifier.weight(1f)) {
                Spacer(Modifier.windowInsetsTopHeight(insets).fillMaxWidth().background(palette.bar))
                TopBar(work, actions)
                Ribbon(work)
                BoxWithConstraints(Modifier.weight(1f).fillMaxWidth()) {
                    Browser(work, Modifier.padding(8.dp))
                    CubeAndCommand(work)
                    NavigationBar(work, Modifier.align(Alignment.BottomCenter).padding(bottom = 8.dp))
                    MarkingMenu(work, maxWidth.value, maxHeight.value)
                }
                Timeline(work)
                Spacer(Modifier.windowInsetsBottomHeight(insets).fillMaxWidth().background(palette.panel))
            }
            Spacer(Modifier.windowInsetsEndWidth(insets).fillMaxHeight().background(palette.panel))
        }
        Questions(work, actions)
    }
}

@Composable
private fun TopBar(work: Workspace, actions: Actions) {
    val c = LocalPalette.current
    val part = work.current
    var fileMenu by remember { mutableStateOf(false) }
    var newMenu by remember { mutableStateOf(false) }
    Row(Modifier.fillMaxWidth().height(44.dp).background(c.bar).padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Box {
            IconButton("menu", "File", { fileMenu = true })
            MenuPopup(fileMenu, { fileMenu = false }) {
                fun item(action: () -> Unit) = { fileMenu = false; action() }
                MenuItem("New Block", onClick = item(work::newBlock))
                MenuItem("Open…", onClick = item(actions::open))
                MenuLine()
                MenuItem("Save", part?.canEdit == true, item { part?.let(actions::save) })
                MenuItem("Save As…", part?.canEdit == true, item { part?.let(actions::saveAs) })
                MenuItem("Export STL…", part?.busy == false, item { part?.let(actions::exportStl) })
                MenuItem("Close", part != null, item { part?.let(actions::close) })
            }
        }
        IconButton("save", "Save", { part?.let(actions::save) }, enabled = part?.canEdit == true)
        IconButton("undo", "Undo", work::undo, enabled = part?.canUndo == true)
        IconButton("redo", "Redo", work::redo, enabled = part?.canRedo == true)
        Spacer(Modifier.width(8.dp))
        val tabs = rememberLazyListState()
        LaunchedEffect(part, work.parts.size) { work.parts.indexOf(part).takeIf { it >= 0 }?.let { tabs.animateScrollToItem(it) } }
        LazyRow(Modifier.weight(1f).fillMaxHeight().padding(top = 6.dp), tabs, horizontalArrangement = Arrangement.spacedBy(2.dp)) {
            itemsIndexed(work.parts, key = { _, p -> p.id }) { _, p -> Tab(p, p === part, { work.select(p) }, { actions.close(p) }) }
        }
        Box {
            IconButton("plus", "New or open", { newMenu = true })
            MenuPopup(newMenu, { newMenu = false }) {
                fun item(action: () -> Unit) = { newMenu = false; action() }
                MenuItem("New Block", onClick = item(work::newBlock))
                MenuItem("Test Part with Round Pocket", onClick = item(work::newTestPart))
                MenuItem("Open…", onClick = item(actions::open))
                if (work.recent.isNotEmpty()) MenuLine()
                for (r in work.recent) MenuItem(r.name, onClick = item { work.open(r.uri) })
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

@Composable
private fun Ribbon(work: Workspace) {
    val c = LocalPalette.current
    val part = work.current
    Box(Modifier.fillMaxWidth().height(112.dp).background(c.panel)) {
        Box(Modifier.at(126.dp, 0.dp).height(28.dp)) {
            Label("SOLID", Modifier.align(Alignment.Center).padding(horizontal = 4.dp), 12, c.accent, bold = true)
            Spacer(Modifier.align(Alignment.BottomCenter).size(48.dp, 2.dp).background(c.accent))
        }
        Box(Modifier.at(8.dp, 30.dp).size(104.dp, 60.dp).background(c.raised, Rounded).border(1.dp, c.line, Rounded), Alignment.Center) { Label("DESIGN", size = 14, bold = true) }
        Row(Modifier.padding(start = 122.dp, top = 30.dp).horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) {
            // Greyed-out tools are the next ones to come.
            Group("CREATE") {
                RibbonTool("sketch", "Create Sketch", enabled = false)
                RibbonTool("extrude", "Extrude", enabled = false)
                RibbonTool("revolve", "Revolve", enabled = false)
                RibbonTool("block", "New Block", work::newBlock)
            }
            Spacer(Modifier.size(1.dp, 68.dp).background(c.line))
            Group("MODIFY") {
                RibbonTool("fillet", if (part?.busy == true) "Working…" else "Fillet", { work.filletOpen = true }, enabled = part?.canEdit == true, lit = work.filletOpen)
                RibbonTool("shell", "Shell", enabled = false)
            }
        }
        Spacer(Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(1.dp).background(c.line))
    }
}

@Composable
private fun Group(title: String, tools: @Composable () -> Unit) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        Row(horizontalArrangement = Arrangement.spacedBy(2.dp)) { tools() }
        Label(title, Modifier.padding(top = 2.dp), 11, LocalPalette.current.dim)
    }
}

@Composable
private fun Browser(work: Workspace, modifier: Modifier) {
    val c = LocalPalette.current
    val scene = work.scene
    var expanded by rememberSaveable { mutableStateOf(true) }
    Panel(modifier.width(218.dp)) {
        Pressable({ expanded = !expanded }, Modifier.fillMaxWidth().height(34.dp), hint = null) {
            Label("BROWSER", Modifier.align(Alignment.CenterStart).padding(start = 10.dp), 11, c.dim, bold = true)
            Glyph(if (expanded) "down" else "right", c.dim, c.dim, 18.dp, Modifier.align(Alignment.CenterEnd).padding(end = 0.dp).then(Modifier.at((-8).dp, 0.dp)))
        }
        if (!expanded) return@Panel
        Spacer(Modifier.fillMaxWidth().height(1.dp).background(c.line))
        Entry(0, "folder", work.current?.name ?: "")
        Entry(1, "grid", "Grid", scene.gridVisible, scene::toggleGrid)
        Entry(1, "block", if (work.current?.isMesh == true) "Mesh1" else "Body1", scene.bodyVisible, scene::toggleBody)
    }
}

@Composable
private fun Entry(depth: Int, glyph: String, name: String, visible: Boolean = true, onToggle: (() -> Unit)? = null) {
    val c = LocalPalette.current
    Row(Modifier.fillMaxWidth().height(34.dp), verticalAlignment = Alignment.CenterVertically) {
        if (onToggle != null) IconButton(if (visible) "eye" else "eyeoff", "Show or hide $name", onToggle, Modifier.padding(start = 2.dp), size = 32.dp)
        Spacer(Modifier.width((depth * 14 + if (onToggle != null) 2 else 36).dp))
        Glyph(glyph, c.dim, c.accent, 17.dp)
        Label(name, Modifier.padding(start = 7.dp, end = 6.dp))
    }
}

@Composable
private fun BoxScope.CubeAndCommand(work: Workspace) {
    val scene = work.scene
    Column(Modifier.align(Alignment.TopEnd).padding(8.dp), horizontalAlignment = Alignment.End) {
        Box(Modifier.size(124.dp).pointerInput(Unit) {}) {
            ViewCube(scene, Modifier.align(Alignment.Center))
            IconButton("home", "Home view", scene::fit, size = 32.dp)
        }
        if (work.filletOpen) FilletWindow(work, Modifier.padding(top = 8.dp))
    }
}

/** Command window like Fusion's: selection, value, OK and Cancel. */
@Composable
private fun FilletWindow(work: Workspace, modifier: Modifier) {
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    val picked = work.scene.edgeSelected
    var text by rememberSaveable { mutableStateOf("2") }
    val value = text.replace(',', '.').toDoubleOrNull()?.takeIf { it > 0 && it <= 1000 }
    val ready = picked && value != null && work.current?.canEdit == true
    fun step(d: Double) { text = Format.number(((value ?: 0.0) + d).coerceIn(0.5, 1000.0)) }
    fun ok() { if (ready) { focus.clearFocus(); work.fillet(value!!) } }
    BackHandler { focus.clearFocus(); work.filletOpen = false }
    Panel(modifier.width(262.dp)) {
        Box(Modifier.fillMaxWidth().height(32.dp).background(c.bar, Rounded), Alignment.CenterStart) { Label("FILLET", Modifier.padding(start = 12.dp), 12, bold = true) }
        Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Label("Edge", Modifier.width(80.dp))
            Box(Modifier.weight(1f).height(32.dp).background(if (picked) c.hover else c.raised, Rounded).border(1.dp, if (picked) c.line else c.accent, Rounded), Alignment.Center) {
                Label(if (picked) "1 selected" else "Select an edge")
            }
        }
        Row(Modifier.padding(start = 12.dp, end = 4.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
            Label("Radius", Modifier.width(72.dp))
            IconButton("minus", "Smaller", { step(-0.5) })
            BasicTextField(
                text, { t -> text = t.filter { it.isDigit() || it == '.' || it == ',' }.take(8) },
                Modifier.weight(1f).height(34.dp).background(c.raised, Rounded).border(1.dp, if (value != null) c.line else c.warning, Rounded).semantics { contentDescription = "Radius in millimetres" },
                textStyle = TextStyle(color = c.text, fontSize = 14.sp, textAlign = TextAlign.Center), singleLine = true, cursorBrush = SolidColor(c.accent),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal, imeAction = ImeAction.Done), keyboardActions = KeyboardActions { ok() },
                decorationBox = { field -> Box(contentAlignment = Alignment.Center) { field() } })
            IconButton("plus", "Larger", { step(0.5) })
        }
        Row(Modifier.align(Alignment.End).padding(12.dp), Arrangement.spacedBy(8.dp)) {
            DialogButton(if (work.current?.busy == true) "Working…" else "OK", ::ok, primary = true, enabled = ready)
            DialogButton("Cancel", { focus.clearFocus(); work.filletOpen = false })
        }
    }
}

@Composable
private fun NavigationBar(work: Workspace, modifier: Modifier) {
    val scene = work.scene
    Panel(modifier) {
        Row(Modifier.padding(horizontal = 4.dp, vertical = 2.dp)) {
            IconButton("fit", "Fit", scene::fit)
            IconButton("plus", "Zoom in", { scene.zoom(1.3f) })
            IconButton("minus", "Zoom out", { scene.zoom(1 / 1.3f) })
            IconButton("grid", "Grid", scene::toggleGrid, lit = scene.gridVisible)
        }
    }
}

/** Marking menu: pen button, right click or a long press. */
@Composable
private fun MarkingMenu(work: Workspace, width: Float, height: Float) {
    val scene = work.scene
    val at = scene.menuAt ?: return
    val c = LocalPalette.current
    val part = work.current
    val x = at.x.coerceIn(120f, maxOf(120f, width - 120))
    val y = at.y.coerceIn(90f, maxOf(90f, height - 90))
    fun close() { scene.menuAt = null }
    BackHandler { close() }
    Box(Modifier.fillMaxSize().pointerInput(Unit) { detectTapGestures { close() } }) {
        Spacer(Modifier.at((x - 14).dp, (y - 14).dp).size(28.dp).border(2.dp, c.accent, CircleShape))
        @Composable
        fun item(name: String, dx: Float, dy: Float, enabled: Boolean, action: () -> Unit) =
            Pressable({ close(); action() }, Modifier.at((x + dx - 46).dp, (y + dy - 20).dp).size(92.dp, 40.dp), enabled, idle = c.panel, border = c.line) {
                Label(name, color = if (enabled) c.text else c.off)
            }
        item("Fillet", 0f, -58f, part?.canEdit == true) { work.filletOpen = true }
        item("Fit", 76f, 0f, true, scene::fit)
        item("Undo", 0f, 58f, part?.canUndo == true, work::undo)
        item("Clear", -76f, 0f, true, scene::clearSelection)
    }
}

@Composable
private fun Timeline(work: Workspace) {
    val c = LocalPalette.current
    val part = work.current
    Column(Modifier.fillMaxWidth().height(BOTTOM_HEIGHT.dp).background(c.panel)) {
        Spacer(Modifier.fillMaxWidth().height(1.dp).background(c.line))
        Row(Modifier.fillMaxSize().padding(horizontal = 8.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
            val steps = rememberLazyListState()
            LaunchedEffect(part?.step) { part?.step?.let { steps.animateScrollToItem(it) } }
            LazyRow(Modifier.weight(1f), steps, horizontalArrangement = Arrangement.spacedBy(3.dp)) {
                itemsIndexed(part?.labels ?: emptyList()) { i, label ->
                    val active = i == part?.step
                    Pressable({ work.goTo(i) }, Modifier.size(40.dp, 38.dp).alpha(if (i > (part?.step ?: 0)) 0.45f else 1f), lit = active, hint = label, idle = c.raised, border = if (active) c.accent else c.line) {
                        Glyph(if (label.startsWith("Fillet")) "fillet" else "block", c.text, c.accent, 22.dp)
                    }
                }
            }
            Label(part?.message ?: "", Modifier.widthIn(max = 330.dp), 12, c.dim)
            Spacer(Modifier.size(1.dp, 24.dp).background(c.line))
            Label(work.scene.selection, size = 12)
            if (work.scene.penInfo.isNotEmpty()) Label(work.scene.penInfo, size = 12, color = c.dim)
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
