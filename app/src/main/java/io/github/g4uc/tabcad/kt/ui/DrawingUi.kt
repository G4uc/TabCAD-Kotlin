package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.calculateCentroid
import androidx.compose.foundation.gestures.calculatePan
import androidx.compose.foundation.gestures.calculateZoom
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.geometry.center
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.toSize
import io.github.g4uc.tabcad.kt.Choice
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Library
import io.github.g4uc.tabcad.kt.Output
import io.github.g4uc.tabcad.kt.Paper
import io.github.g4uc.tabcad.kt.PrintCheck
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.Sheet
import io.github.g4uc.tabcad.kt.Workspace
import io.github.g4uc.tabcad.kt.trace
import kotlinx.coroutines.delay

// The numbers of Side in core/drawing/Drawing.h
private const val FRONT = 0
private const val TOP = 1
private const val BOTTOM = 4
private const val ISO = 6
private val VIEWS = listOf(FRONT to "Front", TOP to "Top", 2 to "Left", 3 to "Right", BOTTOM to "Bottom", 5 to "Back", ISO to "Iso")

/** The toolbar while a drawing is shown */
@Composable
fun DrawingRibbon(work: Workspace, sheet: Sheet, actions: Actions, modifier: Modifier) {
    val paper = sheet.paper
    val free = paper != null && !sheet.part.busy
    Row(modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) {
        Group("ANNOTATE") {
            RibbonTool("select", "Select", { sheet.dimensioning = false; work.draw("clear") }, free, !sheet.dimensioning, 50.dp)
            RibbonTool("dimension", "Dimension", { sheet.dimensioning = true; work.draw("clear") }, free, sheet.dimensioning, 50.dp)
            RibbonTool("block", "Overall", { work.draw("overall ${if (paper?.overall == true) 0 else 1}") }, free, paper?.overall == true, 50.dp)
            RibbonTool("delete", "Delete", { work.draw("delete") }, free && paper != null && (paper.view >= 0 || paper.dimension >= 0), width = 50.dp)
        }
        Divider()
        Group("VIEWS") {
            for ((side, name) in VIEWS) RibbonTool("cube", name, { work.draw("view $side") }, free && (paper?.views != setOf(side)), paper != null && side in paper.views, 50.dp)
            RibbonTool("fit", "Arrange", { work.draw("arrange") }, free, width = 50.dp)
        }
        Divider()
        Group("OUTPUT") {
            RibbonTool("paper", "PDF", { actions.export(sheet.part, Output.Pdf) }, free, width = 50.dp)
            RibbonTool("paper", "DXF", { actions.export(sheet.part, Output.Dxf) }, free, width = 50.dp)
            RibbonTool("share", "Share PDF", { actions.share(sheet.part, Output.Pdf) }, free, width = 50.dp)
        }
    }
}

/** The paper in place of the 3D view: the pen selects and moves what is on it, fingers move the paper. Without the pen mode a pen moves it too. */
@Composable
fun BoxScope.DrawingView(work: Workspace, sheet: Sheet, settings: Settings) {
    val c = LocalPalette.current
    val penMode = settings.penMode
    val place = remember { WindowPlace(settings) }
    val paper = sheet.paper
    var area by remember { mutableStateOf(Size.Zero) }
    var zoom by remember(sheet) { mutableFloatStateOf(1f) }
    var pan by remember(sheet) { mutableStateOf(Offset.Zero) }
    var moving by remember(sheet) { mutableStateOf<Pair<Paper.Held, Offset>?>(null) } // and how far, in mm
    val now by rememberUpdatedState(paper)
    var hover by remember(sheet) { mutableStateOf<Pair<Offset, Float>?>(null) } // the pen above the paper: where, and its reach
    var edge by remember(sheet) { mutableStateOf<FloatArray?>(null) }
    LaunchedEffect(hover, sheet.dimensioning, paper) { edge = hover?.takeIf { sheet.dimensioning }?.let { (at, reach) -> work.edgeNear(sheet, at.x, at.y, reach) } }
    fun scale(p: Paper) = zoom * minOf(area.width / (p.width + 16), area.height / (p.height + 16)).coerceAtLeast(0.01f) // pixels per mm
    fun corner(p: Paper) = area.center + pan - Offset(p.width, p.height) * (scale(p) / 2)
    BackHandler { if (paper != null && (paper.view >= 0 || paper.dimension >= 0 || paper.picks > 0)) work.draw("clear") else if (sheet.dimensioning) sheet.dimensioning = false else work.closeDrawing() }

    Box(Modifier.fillMaxSize().background(if (c.dark) Color(0xFF20262D) else Color(0xFFB9C1C9)).clipToBounds().onSizeChanged { area = it.toSize() }.pointerInput(sheet) {
        awaitPointerEventScope {
            while (true) {
                val e = awaitPointerEvent()
                val one = e.changes.firstOrNull() ?: continue
                val p = now
                hover = if (p == null || e.type == PointerEventType.Exit || one.type == PointerType.Touch || e.changes.any { it.pressed }) null
                    else ((one.position - corner(p)) / scale(p)).let { Offset(it.x, p.height - it.y) } to 8.dp.toPx() / scale(p)
            }
        }
    }.pointerInput(sheet, penMode) {
        awaitEachGesture {
            val down = awaitFirstDown(requireUnconsumed = false)
            down.consume()
            var lead = down
            var start = down.position
            var moved = false
            var several = false
            var hold: Paper.Held? = null
            fun take() { // what this pointer would move
                val p = now ?: return
                val finger = lead.type == PointerType.Touch
                val at = (start - corner(p)) / scale(p)
                val h = p.at(at.x, at.y, (if (finger) 10.dp else 6.dp).toPx() / scale(p))?.takeIf { !sheet.dimensioning || it.dimension && p.picks == 0 }
                val chosen = h != null && if (h.dimension) p.dimension == h.id else p.view == h.id
                hold = h?.takeIf { chosen || h.dimension && (!finger || !penMode) || !finger }
                moved = false
                moving = null
            }
            take()
            while (true) {
                val e = awaitPointerEvent()
                val pressed = e.changes.filter { it.pressed }
                e.changes.forEach { it.consume() }
                val p = now
                if (pressed.isEmpty() || p == null) break
                // A resting hand does nothing once the pen is there.
                val pen = pressed.firstOrNull { it.type == PointerType.Stylus || it.type == PointerType.Eraser }
                if (pen != null && lead.type == PointerType.Touch) { lead = pen; start = pen.position; several = false; take() }
                if (pen == null && (lead.type == PointerType.Stylus || lead.type == PointerType.Eraser)) break // it was lifted, and the hand may stay
                if (pen == null && pressed.size > 1) {
                    several = true
                    moving = null
                    val by = e.calculateZoom().let { (zoom * it).coerceIn(0.5f, 40f) / zoom }
                    val centre = e.calculateCentroid()
                    if (centre != Offset.Unspecified) pan = (pan - (centre - area.center)) * by + (centre - area.center) + e.calculatePan()
                    zoom *= by
                    continue
                }
                if (several) continue // a finger that is left over
                val one = pen ?: pressed[0]
                val way = one.position - start
                if (!moved && way.getDistance() > (if (pen != null) 5.dp else 10.dp).toPx()) moved = true
                if (!moved) continue
                val h = hold
                if (h == null) {
                    if (pen == null || !penMode) { pan += one.position - one.previousPosition; trace("paper moved") }
                    continue
                }
                moving = h to way / scale(p)
            }
            val p = now
            val drop = moving
            moving = null
            if (p == null || several) return@awaitEachGesture
            if (drop != null) work.draw("move ${if (drop.first.dimension) 1 else 0} ${drop.first.id} ${drop.second.x} ${-drop.second.y}")
            else if (!moved) {
                val at = (start - corner(p)) / scale(p)
                val reach = (if (lead.type == PointerType.Touch) 14.dp else 8.dp).toPx() / scale(p)
                work.draw("tap ${at.x} ${p.height - at.y} $reach ${if (sheet.dimensioning) 1 else 0}")
            }
        }
    }) {
        if (paper != null) Canvas(Modifier.fillMaxSize()) {
            val k = scale(paper)
            val at = corner(paper)
            drawRect(Color.Black.copy(alpha = 0.25f), at + Offset(3.dp.toPx(), 3.dp.toPx()), Size(paper.width, paper.height) * k)
            drawRect(Color.White, at, Size(paper.width, paper.height) * k)
            val canvas = drawContext.canvas.nativeCanvas
            canvas.save()
            canvas.translate(at.x, at.y)
            canvas.scale(k, k)
            paper.draw(canvas, 1.1f / k)
            canvas.restore()
            moving?.let { (h, by) ->
                val box = paper.held.first { it.dimension == h.dimension && it.id == h.id }.area // of the number or the view
                drawRect(Color(0xFF0B84E8), at + Offset(box.left + by.x, box.top + by.y) * k, Size(box.width(), box.height()) * k, style = Stroke(2.dp.toPx()))
            }
            val over = edge
            if (over != null) drawPath(androidx.compose.ui.graphics.Path().apply { for (i in over.indices step 2) { val q = at + Offset(over[i], paper.height - over[i + 1]) * k; if (i == 0) moveTo(q.x, q.y) else lineTo(q.x, q.y) } }, Color(0xFF38ABDF), style = Stroke(4.dp.toPx()))
            else hover?.let { (q, reach) -> paper.at(q.x, paper.height - q.y, reach)?.takeIf { it.dimension || !sheet.dimensioning } }?.let { h ->
                val box = paper.held.first { it.dimension == h.dimension && it.id == h.id }.area
                drawRect(Color(0x9038ABDF), at + Offset(box.left, box.top) * k, Size(box.width(), box.height()) * k, style = Stroke(1.5.dp.toPx()))
            }
        }
    }
    if (paper == null) return
    val hint = if (!sheet.dimensioning) "" else when (paper.picks) { 0 -> "Tap an edge or circle"; 1 -> "Tap a free place for the number, or a second edge"; else -> "Tap a free place for the number" }
    if (hint.isNotEmpty()) Panel(Modifier.align(Alignment.TopCenter).padding(top = 8.dp)) { Label(hint, Modifier.padding(12.dp, 8.dp)) }
    SideWindow(place, 8.dp) { SheetPanel(work, sheet, paper, settings, Modifier.aboveKeyboard()) }
    Panel(Modifier.align(Alignment.BottomStart).padding(8.dp)) { // the title block is on the right
        Row(Modifier.padding(horizontal = 4.dp, vertical = 2.dp)) {
            IconButton("fit", "Fit", { zoom = 1f; pan = Offset.Zero })
            IconButton("plus", "Zoom in", { zoom = (zoom * 1.3f).coerceAtMost(40f); pan *= 1.3f })
            IconButton("minus", "Zoom out", { zoom = (zoom / 1.3f).coerceAtLeast(0.5f); pan /= 1.3f })
        }
    }
}

private val PAPER = Choice("paper", "Paper", listOf("A4", "A3", "A2", "A1", "Letter").map { it to it })
private val WAY = Choice("landscape", "Direction", listOf("1" to "Landscape", "0" to "Portrait"))
private val SCALE = Choice("scale", "Scale", listOf("0" to "Automatic", "10" to "10:1", "5" to "5:1", "2" to "2:1", "1" to "1:1", "0.5" to "1:2", "0.2" to "1:5", "0.1" to "1:10", "0.05" to "1:20", "0.02" to "1:50", "0.01" to "1:100"))
private val METHOD = Choice("first", "Projection", listOf("1" to "First Angle", "0" to "Third Angle"))

@Composable
private fun SheetPanel(work: Workspace, sheet: Sheet, paper: Paper, settings: Settings, modifier: Modifier) {
    val c = LocalPalette.current
    var adding by remember { mutableStateOf(false) }
    var changed by remember { mutableStateOf(false) }
    fun change(command: String) { changed = true; work.draw(command) }
    LaunchedEffect(paper) { // the next drawing begins with the same fields and people
        if (!changed) return@LaunchedEffect
        changed = false
        settings.titleBlock = "block ${paper.block.joinToString(" ")}" + KEPT.filter { paper[it].isNotEmpty() }.joinToString("") { "\n$it ${paper[it]}" }
    }
    Panel(modifier.width(270.dp)) {
        Heading("SHEET")
        Column(Modifier.heightIn(max = 440.dp).verticalScroll(rememberScrollState()).padding(bottom = 10.dp)) {
            for ((field, value) in listOf(PAPER to paper["paper"], WAY to if (paper.landscape) "1" else "0", SCALE to paper.wantedScale, METHOD to if (paper.firstAngle) "1" else "0"))
                ChoiceRow(field, value) { work.draw("${field.key} $it") }
            Toggle("Hidden edges", paper.hidden) { work.draw("hidden ${if (paper.hidden) 0 else 1}") }
            Toggle("Tangent edges", paper.tangent) { work.draw("tangent ${if (paper.tangent) 0 else 1}") }
            Spacer(Modifier.fillMaxWidth().height(1.dp).background(c.line))
            Label("TITLE BLOCK", Modifier.padding(start = 12.dp, top = 10.dp), 11, c.dim, bold = true)
            for (f in FIELDS) if (f.key in paper.block) key(f.key, paper[f.key]) {
                var text by remember { mutableStateOf(paper[f.key]) }
                fun done() { if (text.trim() != paper[f.key]) change("${f.key} ${text.trim()}") }
                Row(Modifier.padding(start = 12.dp, end = 4.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                    Label(f.title, Modifier.width(84.dp).padding(end = 4.dp), 12, lines = 2)
                    if (f.made) Label("Fills itself in", Modifier.weight(1f).padding(start = 8.dp), 12, c.dim)
                    else TextBox(text, { text = it }, f.title, Modifier.weight(1f), "", ::done, ::done, letters = true)
                    IconButton("close", "Take ${f.title} away", { change("remove ${f.key}") }, size = 32.dp)
                }
            }
            Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 10.dp), Arrangement.spacedBy(6.dp)) {
                Box(Modifier.weight(1f)) {
                    DialogButton("Add Field…", { adding = true }, Modifier.fillMaxWidth(), enabled = paper.block.size < FIELDS.size)
                    MenuPopup(adding, { adding = false }) {
                        for (f in FIELDS.filter { it.key !in paper.block }.sortedBy { it.title }) MenuItem(if (f.needed) "${f.title}  (EU standard)" else f.title) { adding = false; change("add ${f.key}") }
                    }
                }
                DialogButton("EU Standard", { change("standard") }, Modifier.weight(1f))
            }
            val missing = FIELDS.filter { it.needed && (it.key !in paper.block || paper[it.key].isEmpty()) }
            Label(if (missing.isEmpty()) "Everything that EN ISO 7200 wants is there." else "EN ISO 7200 also wants: ${missing.joinToString { it.title.lowercase() }}.", Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 11, c.dim, lines = 4)
        }
    }
}
/** A field of the title block: [needed] by EN ISO 7200, or [made] by the drawing itself. The same keys are in core/drawing/Drawing.cpp. */
private class BlockField(val key: String, val title: String, val needed: Boolean = false, val made: Boolean = false)
private val FIELDS = listOf(
    BlockField("title", "Title", true), BlockField("subtitle", "Supplementary title"), BlockField("number", "Identification number", true), BlockField("revision", "Revision"),
    BlockField("owner", "Legal owner", true), BlockField("author", "Created by", true), BlockField("approved", "Approved by", true), BlockField("date", "Date of issue", true),
    BlockField("page", "Sheet", true), BlockField("language", "Language"), BlockField("type", "Document type", true), BlockField("status", "Document status"),
    BlockField("class", "Classification"), BlockField("department", "Responsible department"), BlockField("reference", "Technical reference"), BlockField("material", "Material"),
    BlockField("tolerance", "General tolerances"), BlockField("surface", "Surface texture"), BlockField("mass", "Mass"),
    BlockField("scale", "Scale", made = true), BlockField("projection", "Projection", made = true), BlockField("units", "Units", made = true), BlockField("paper", "Paper size", made = true))
private val KEPT = listOf("owner", "author", "approved", "department", "reference", "language", "tolerance")

/** Files for 3D printing, with a look at what the printer will get */
@Composable
fun ExportWindow(work: Workspace, actions: Actions) {
    val part = work.current ?: return
    if (!work.exportOpen) return
    val c = LocalPalette.current
    val shape = RoundedCornerShape(6.dp)
    val close = { work.exportOpen = false }
    var output by rememberSaveable { mutableStateOf(Output.ThreeMf) }
    var quality by rememberSaveable { mutableStateOf(1) }
    var check by remember { mutableStateOf<PrintCheck?>(null) }
    var name by remember(part) { mutableStateOf(part.name) }
    var slow by remember { mutableStateOf(false) }
    LaunchedEffect(part, quality) { check = null; check = work.printCheck(part, quality) }
    LaunchedEffect(check) { slow = false; if (check == null) { delay(4000); slow = true } }
    val called = Library.clean(name).ifEmpty { part.name }
    ScaledDialog(close) {
        val keyboard = LocalSoftwareKeyboardController.current
        Column(Modifier.widthIn(max = 480.dp).background(c.panel, shape).border(1.dp, c.line, shape)) {
            Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 18.dp, end = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Label("3D Print", Modifier.weight(1f), 17, bold = true)
                IconButton("close", "Close 3D print", close)
            }
            MenuLine()
            Column(Modifier.padding(start = 18.dp, end = 18.dp, bottom = 18.dp)) {
                Row(Modifier.fillMaxWidth().padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                    Label("Name", Modifier.width(96.dp), 14)
                    TextBox(name, { name = it.take(80) }, "Model name", Modifier.weight(1f), "Name", {}, { keyboard?.hide() }, letters = true) // it covers the buttons; without the focus this only field of the window would get it again
                }
                Switcher("Format", Output.PRINT.map { it to it.title }, output) { output = it }
                if (!part.isMesh) Switcher("Quality", listOf(0 to "Coarse", 1 to "Medium", 2 to "Fine"), quality) { quality = it }
                val now = check
                Column(Modifier.fillMaxWidth().padding(vertical = 8.dp).background(c.raised, Rounded).border(1.dp, if (now != null && now.open > 0) c.warning else c.line, Rounded).padding(12.dp), Arrangement.spacedBy(4.dp)) {
                    if (now == null) Label(if (slow) "Still checking. A model with threads takes a while…" else "Checking the model…", color = c.dim)
                    else {
                        Label(now.size.joinToString(" × ") { Format.number(it) } + " mm", size = 14)
                        Label("${Format.number(now.volume / 1000)} cm³, ${now.triangles} triangles", color = c.dim)
                        Label(if (now.open == 0) "The model is closed and can be printed." else "The model has holes (${now.open} open edges). The print may fail.", color = if (now.open == 0) c.text else c.warning, lines = 2)
                    }
                }
                Label(when (output) {
                    Output.Stl -> "STL works everywhere. It has no units: choose millimetres when the slicer asks."
                    Output.Obj -> "OBJ is for other 3D programs. It has no units: they are millimetres."
                    else -> "3MF keeps the units, so it is the best choice for a slicer."
                }, size = 12, color = c.dim, lines = 2)
                Row(Modifier.padding(top = 14.dp).align(Alignment.End), Arrangement.spacedBy(8.dp)) {
                    DialogButton("Share…", { close(); actions.share(part, output, quality, called) })
                    DialogButton("Save File…", { close(); actions.export(part, output, quality, called) }, primary = true)
                }
            }
        }
    }
}
