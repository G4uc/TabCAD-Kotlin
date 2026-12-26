package io.github.g4uc.tabcad.kt.ui

import android.graphics.Paint
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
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
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size as Extent
import androidx.compose.ui.geometry.toRect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.PathFillType
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.Form
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Letters
import io.github.g4uc.tabcad.kt.Native
import io.github.g4uc.tabcad.kt.Scene3D
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.Size
import io.github.g4uc.tabcad.kt.SketchState
import io.github.g4uc.tabcad.kt.Words
import io.github.g4uc.tabcad.kt.ToolTab
import io.github.g4uc.tabcad.kt.Workspace

/** The toolbar while a sketch is open */
@Composable
fun SketchRibbon(work: Workspace, settings: Settings, actions: Actions, modifier: Modifier) =
    Row(modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) { Sections(ToolTab.Sketch, work, settings, actions) }

/** Constraints; the ones that fit the selection stand out. */
@Composable
fun SmallTools(tools: List<Command>, work: Workspace, actions: Actions) {
    val c = LocalPalette.current
    val possible = work.scene.possible
    Column {
        for (row in tools.chunked(((tools.size + 1) / 2).coerceAtLeast(1))) Row {
            for (t in row) {
                val fits = t.rule in possible
                val on = if (t.rule < 0) t.enabled(work) else possible.isEmpty() || fits // tools of other sections can stand here, too
                Pressable({ t.run(work, actions) }, Modifier.size(38.dp, 30.dp), lit = t.lit(work), hint = t.title, border = if (fits) c.accent else Color.Transparent) {
                    Glyph(t.glyph, if (on) c.text else c.off, if (on) c.accent else c.off, 20.dp)
                }
            }
        }
    }
}
@Composable
internal fun Divider() = Spacer(Modifier.size(1.dp, 68.dp).background(LocalPalette.current.line))

@Composable
fun FinishButton(name: String, onClick: () -> Unit, modifier: Modifier) {
    val c = LocalPalette.current
    val green = if (c.contrast) c.accent else Color(0xFF2E9E4F)
    Pressable(onClick, modifier.size(104.dp, 76.dp), idle = c.raised, border = green, hint = name) {
        Column(horizontalAlignment = Alignment.CenterHorizontally) {
            Glyph("check", green, green, 32.dp)
            Label(name.uppercase(), Modifier.padding(top = 4.dp), 11, bold = true)
        }
    }
}

/** Options at the side, like Fusion's sketch palette */
@Composable
fun SketchPalette(work: Workspace, actions: Actions, modifier: Modifier) {
    val scene = work.scene
    val sketch = scene.sketch ?: return
    var sides by rememberSaveable { mutableStateOf("6") }
    var radius by rememberSaveable { mutableStateOf("5") }
    val pen = work.freePen
    var snaps by rememberSaveable { mutableStateOf(true) }
    val focus = LocalFocusManager.current
    BackHandler { if (sketch.tool == 0 && sketch.selected == 0 && !scene.projecting) work.finishSketch() else { scene.project(false); scene.sketchDo(Native.SKETCH_ESCAPE) } }
    val shape = SHAPES[sketch.tool]
    val writing = sketch.tool == Command.Text.tool || sketch.text != 0
    Panel(modifier.width(224.dp)) {
        val command = if (scene.projecting) Command.Project else if (sketch.tool == Command.CONSTRAIN) Command.entries.firstOrNull { it.rule == sketch.rule } else Command.entries.firstOrNull { it.tool == sketch.tool && it != Command.Select }
        val edits = !writing && shape == null && command != null && command != Command.Freehand // works on what is there
        Heading(if (writing) "TEXT" else shape?.name?.uppercase() ?: command?.title?.uppercase() ?: "SKETCH PALETTE")
        Column(Modifier.verticalScroll(rememberScrollState())) {
        if (writing) TextOptions(work, actions, sketch.text)
        else if (shape != null) key(sketch.tool, work.sketch) { ShapeOptions(work, shape, sketch) }
        if (sketch.tool == Command.Mirror.tool) MirrorOptions(scene, sketch)
        else if (edits) Label(scene.hint, Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp, bottom = 2.dp), 12, LocalPalette.current.dim, lines = 4)
        if (sketch.tool == Command.Corner.tool) Option(CORNER, radius, { focus.clearFocus() }) { t ->
            radius = t
            Form.number(t)?.takeIf { it > 0 }?.let { scene.sketchDo(Native.SKETCH_RADIUS, it) }
        }
        if (edits && sketch.tool != Command.Mirror.tool) DialogButton("Done", { focus.clearFocus(); scene.useTool(Command.Select.tool) }, Modifier.padding(start = 10.dp, end = 10.dp, top = 8.dp, bottom = 4.dp).fillMaxWidth(), primary = true)
        if (sketch.tool == Command.Spline.tool) DialogButton("End Spline", { scene.sketchDo(Native.SKETCH_SIZES_DONE) }, Modifier.padding(start = 10.dp, end = 10.dp, top = 8.dp).fillMaxWidth(), enabled = sketch.placed > 1)
        if (sketch.tool == Command.Line.tool || sketch.tool == Command.Centerline.tool) Toggle("Centerline", sketch.tool == Command.Centerline.tool) {
            scene.useTool(if (sketch.tool == Command.Centerline.tool) Command.Line.tool else Command.Centerline.tool)
        }
        if (sketch.tool == Command.Select.tool && !writing && !scene.projecting && sketch.centred > 0) Toggle("Centerline", sketch.centred == 2) { scene.useTool(Command.Centerline.tool) } // of the selected lines
        if (!writing && !edits) Toggle("Construction", sketch.construction) { scene.sketchDo(Native.SKETCH_CONSTRUCTION) }
        Toggle("Snap to grid", snaps) { snaps = !snaps; scene.sketchDo(Native.SKETCH_GRID, if (snaps) 1.0 else 0.0) }
        if (work.current?.hasBody == true) Toggle("Show bodies", scene.bodiesInSketch) { scene.showBodies(!scene.bodiesInSketch) }
        if (sketch.tool == Command.Polygon.tool) Option(SIDES, sides, { focus.clearFocus() }) { t ->
            sides = t
            Form.number(t)?.takeIf { it in 3.0..64.0 }?.let { scene.sketchDo(Native.SKETCH_SIDES, it) }
        }
        if (sketch.tool == Command.Freehand.tool) {
            fun setPen() {
                Form.number(pen.width)?.takeIf { it >= 0 }?.let { scene.sketchDo(Native.SKETCH_WIDTH, it) }
                scene.sketchDo(Native.SKETCH_ERASER, if (pen.erases) Form.number(pen.rubber)?.takeIf { it > 0 } ?: 5.0 else 0.0)
            }
            fun choose(t: String) { if (pen.erases) pen.rubber = t else pen.width = t; setPen() }
            val width = if (pen.erases) pen.rubber else pen.width
            Row(Modifier.padding(start = 8.dp, end = 8.dp, top = 6.dp)) {
                for (erases in listOf(false, true)) Pressable({ focus.clearFocus(); pen.erases = erases; setPen() }, Modifier.weight(1f).height(38.dp), lit = pen.erases == erases,
                    border = if (pen.erases == erases) LocalPalette.current.accent else Color.Transparent, hint = if (erases) "Eraser" else "Pen") {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Glyph(if (erases) "eraser" else "freehand", LocalPalette.current.text, LocalPalette.current.accent, 20.dp)
                        Label(if (erases) "Eraser" else "Pen", Modifier.padding(start = 6.dp))
                    }
                }
            }
            Toggle("Auto-connect", pen.joins) { pen.joins = !pen.joins; scene.sketchDo(Native.SKETCH_JOIN, if (pen.joins) 1.0 else 0.0) }
            Label(if (pen.erases) "Eraser width" else "Pen width", Modifier.padding(start = 12.dp, top = 6.dp))
            Option(PEN, width, { focus.clearFocus() }, if (pen.erases) 0.5 else 0.0, ::choose)
            Row(Modifier.padding(horizontal = 8.dp)) {
                for (w in if (pen.erases) RUBBERS else PENS) Pressable({ focus.clearFocus(); choose(w) }, Modifier.weight(1f).height(34.dp), lit = Form.number(width) == Form.number(w), hint = if (w == "0") "Thin line" else if (pen.erases) "Eraser $w mm" else "Pen $w mm") {
                    Label(if (w == "0") "Line" else w, size = 12)
                }
            }
        }
        DialogButton("Look At", scene::lookAtSketch, Modifier.padding(10.dp).fillMaxWidth())
        }
    }
    key(work.sketch) { // a new editor starts with its own values
        LaunchedEffect(Unit) {
            Form.number(sides)?.let { scene.sketchDo(Native.SKETCH_SIDES, it) }
            Form.number(radius)?.let { scene.sketchDo(Native.SKETCH_RADIUS, it) }
            Form.number(pen.width)?.takeIf { it >= 0 }?.let { scene.sketchDo(Native.SKETCH_WIDTH, it) }
            pen.erases = false
            scene.sketchDo(Native.SKETCH_JOIN, if (pen.joins) 1.0 else 0.0)
            scene.sketchDo(Native.SKETCH_GRID, if (snaps) 1.0 else 0.0)
        }
    }
}

/** What is mirrored, and over which line. A tap on a field makes the next taps go there. */
@Composable
private fun MirrorOptions(scene: Scene3D, sketch: SketchState) {
    val c = LocalPalette.current
    for (line in listOf(false, true)) {
        val active = sketch.picksAxis == line
        val text = if (line) if (sketch.axis != 0) "1 line" else "Tap a line" else if (sketch.selected > 0) "${sketch.selected} selected" else "Tap curves"
        Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Label(if (line) "Mirror Line" else "Objects", Modifier.width(76.dp))
            Pressable({ scene.sketchDo(Native.SKETCH_PICK_AXIS, if (line) 1.0 else 0.0) }, Modifier.weight(1f).height(34.dp), idle = if (if (line) sketch.axis == 0 else sketch.selected == 0) c.raised else c.hover,
                border = if (active) c.accent else c.line, hint = "${if (line) "Mirror Line" else "Objects"}: $text") { Label(text, Modifier.padding(horizontal = 8.dp)) }
        }
    }
    Row(Modifier.fillMaxWidth().padding(12.dp), Arrangement.spacedBy(8.dp, Alignment.End)) {
        DialogButton("OK", { scene.sketchDo(Native.SKETCH_MIRROR) }, primary = true, enabled = sketch.axis != 0 && sketch.selected > 0)
        DialogButton("Cancel", { scene.useTool(Command.Select.tool) })
    }
}

/** What can be chosen while a shape is drawn. The order of [ways] and the meaning of [sizes] are the ones of SketchEditor::setWay() in C++. */
private class Shape(val name: String, val ways: List<Pair<String, String>>, val sizes: (way: Int) -> List<String>)
private val SHAPES = mapOf(
    Command.Line.tool to Shape("Line", emptyList()) { listOf("Length", "Angle") },
    Command.Centerline.tool to Shape("Line", emptyList()) { listOf("Length", "Angle") },
    Command.Rectangle.tool to Shape("Rectangle", listOf("2 Points" to "rectangle", "Center" to "rectanglemiddle", "3 Points" to "rectangleturned")) { listOf("Width", "Height") },
    Command.Circle.tool to Shape("Circle", listOf("Center" to "circle", "2 Points" to "circle2", "3 Points" to "circle3")) { if (it == 2) emptyList() else listOf("Diameter") },
    Command.Arc.tool to Shape("Arc", listOf("3 Points" to "arc", "Center" to "arcmiddle")) { if (it == 1) listOf("Radius", "Angle") else listOf("Radius") },
    Command.Polygon.tool to Shape("Polygon", listOf("To corner" to "polygon", "To side" to "polygonside")) { if (it == 1) listOf("Across") else listOf("Diameter") },
    Command.Slot.tool to Shape("Slot", emptyList()) { listOf("Length", "Width") },
    Command.Ellipse.tool to Shape("Ellipse", emptyList()) { listOf("Radius 1", "Radius 2") },
    Command.Spline.tool to Shape("Spline", emptyList()) { emptyList() },
    Command.Offset.tool to Shape("Offset", listOf("Chain" to "offset", "One curve" to "offsetone")) { listOf("Distance") },
)

@Composable
private fun ShapeOptions(work: Workspace, shape: Shape, sketch: SketchState) {
    val c = LocalPalette.current
    val scene = work.scene
    val focus = LocalFocusManager.current
    val way = if (shape.ways.isEmpty()) 0 else work.ways[sketch.tool] ?: 0
    val offset = sketch.tool == Command.Offset.tool
    val fields = if (offset && work.copies == 1) listOf("Distance", "Distance 2") else shape.sizes(way)
    var typed by remember(way) { mutableStateOf(List(2) { "" }) }
    var error by remember(way) { mutableStateOf<String?>(null) }
    fun type(i: Int, text: String) { typed = typed.mapIndexed { k, t -> if (k == i) text else t }; error = scene.setSizes(typed[0], typed[1]) }
    LaunchedEffect(work.copies) { if (offset) { scene.sketchDo(Native.SKETCH_COPIES, work.copies.toDouble()); if (work.copies != 1 && typed[1].isNotEmpty()) type(1, "") } }
    LaunchedEffect(way) { scene.sketchDo(Native.SKETCH_WAY, way.toDouble()); scene.setSizes(typed[0], typed[1]) }
    LaunchedEffect(sketch.version) { if (shape.ways.isEmpty() && fields.getOrNull(1) == "Angle") { typed = List(2) { "" }; scene.setSizes("", "") } } // each line has its own length
    if (shape.ways.isNotEmpty()) Row(Modifier.padding(start = 8.dp, end = 8.dp, top = 6.dp)) {
        shape.ways.forEachIndexed { i, (name, glyph) ->
            Pressable({ focus.clearFocus(); work.ways[sketch.tool] = i }, Modifier.weight(1f).height(52.dp), lit = way == i, hint = "${shape.name} $name", border = if (way == i) c.accent else Color.Transparent) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) { Glyph(glyph, c.text, c.accent, 24.dp); Label(name, size = 11) }
            }
        }
    }
    if (offset) Row(Modifier.padding(start = 8.dp, end = 8.dp, top = 6.dp)) {
        listOf("One Side", "Both Sides", "Symmetric").forEachIndexed { i, name ->
            Pressable({ focus.clearFocus(); work.copies = i }, Modifier.weight(1f).height(34.dp), lit = work.copies == i, hint = "Offset $name", border = if (work.copies == i) c.accent else Color.Transparent) { Label(name, size = 11) }
        }
    }
    fields.forEachIndexed { i, name ->
        Row(Modifier.padding(start = 12.dp, end = 6.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
            Label(name, Modifier.width(66.dp))
            ValueField(typed[i], { type(i, it) }, "$name of the shape", Modifier.weight(1f), if (name == "Angle") "°" else "mm", error != null && typed[i].isNotEmpty(), parameters = work.current?.parameters.orEmpty().map { it.name },
                onDone = { focus.clearFocus(); scene.sketchDo(Native.SKETCH_SIZES_DONE) })
            IconButton("close", "Leave the ${name.lowercase()} to the pen", { focus.clearFocus(); type(i, "") }, enabled = typed[i].isNotEmpty(), size = 34.dp)
        }
    }
    error?.let { Label(it, Modifier.padding(start = 12.dp, end = 12.dp, top = 4.dp), 12, c.warning, lines = 3) }
    if (fields.isNotEmpty()) Label("Empty: as you draw it", Modifier.padding(start = 12.dp, top = 4.dp, bottom = 2.dp), 11, c.dim)
    Spacer(Modifier.padding(vertical = 4.dp).height(1.dp).fillMaxWidth().background(c.line))
}

/** The letters of a font, so that its name shows what it looks like */
@Composable
private fun previewOf(font: String): FontFamily? = remember(font, Letters.fonts) { Letters.preview(font)?.let { FontFamily(it) } }

/** The letters and sizes of the selected text, or of the next one */
@Composable
private fun TextOptions(work: Workspace, actions: Actions, id: Int) {
    val c = LocalPalette.current
    val scene = work.scene
    val focus = LocalFocusManager.current
    var words by remember { mutableStateOf(work.words) }
    var error by remember { mutableStateOf<String?>(null) }
    var choosing by remember { mutableStateOf(false) }
    fun change(w: Words) { words = w; if (w.text.isNotBlank()) work.words = w; error = scene.setWords(w)
        if (id != 0 && error == null) scene.words()?.let { words = w.copy(height = it.height, angle = it.angle) } // dimensions around the text may decide them
    }
    LaunchedEffect(id) { if (id == 0) change(work.words) else scene.words()?.let { words = it; work.words = it } }
    LaunchedEffect(work.newFont) { work.newFont?.let { work.newFont = null; change(words.copy(font = it)) } }
    TextBox(words.text, { change(words.copy(text = it.take(100))) }, "Text of the sketch", Modifier.padding(start = 10.dp, end = 10.dp, top = 8.dp).fillMaxWidth(), "Text", { if (words.text.isBlank()) change(work.words) }, { focus.clearFocus() }, letters = true)
    Row(Modifier.padding(start = 10.dp, end = 10.dp, top = 8.dp), Arrangement.spacedBy(4.dp), Alignment.CenterVertically) {
        Box(Modifier.weight(1f)) {
            val name = Letters.name(words.font)
            Pressable({ focus.clearFocus(); choosing = true }, Modifier.fillMaxWidth().height(34.dp), idle = c.raised, border = c.line, hint = "Font: $name") {
                Label(name, Modifier.align(Alignment.CenterStart).padding(start = 10.dp, end = 30.dp), 15, font = previewOf(words.font))
                Glyph("down", c.dim, c.dim, 18.dp, Modifier.align(Alignment.CenterEnd))
            }
            MenuPopup(choosing, { choosing = false }) {
                for ((font, title) in Letters.fonts) key(font) {
                    Pressable({ choosing = false; change(words.copy(font = font)) }, Modifier.fillMaxWidth().height(44.dp), lit = font == words.font, hint = "Font $title") {
                        Label(title, Modifier.align(Alignment.CenterStart).padding(start = 14.dp, end = if (Letters.isOwn(font)) 48.dp else 14.dp), 18, font = previewOf(font))
                        if (Letters.isOwn(font)) Box(Modifier.align(Alignment.CenterEnd).padding(end = 4.dp)) { IconButton("close", "Remove the font $title", { Letters.remove(font) }, size = 34.dp) }
                    }
                }
                MenuLine()
                PictureItem("Add Font…", true, "plus") { choosing = false; actions.addFont() }
            }
        }
        for ((bit, name) in listOf(Letters.BOLD to "Bold", Letters.ITALIC to "Italic")) {
            val on = words.style and bit != 0
            Pressable({ focus.clearFocus(); change(words.copy(style = words.style xor bit)) }, Modifier.size(34.dp), lit = on, hint = name, border = if (on) c.accent else c.line) { Label(name.take(1), bold = bit == Letters.BOLD) }
        }
    }
    for (high in listOf(true, false)) Row(Modifier.padding(start = 12.dp, end = 10.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Label(if (high) "Height" else "Angle", Modifier.width(66.dp))
        ValueField(if (high) words.height else words.angle, { change(if (high) words.copy(height = it) else words.copy(angle = it)) }, if (high) "Height of the text" else "Angle of the text", Modifier.weight(1f), if (high) "mm" else "°", error != null,
            parameters = work.current?.parameters.orEmpty().map { it.name }, onDone = { focus.clearFocus() })
    }
    error?.let { Label(it, Modifier.padding(start = 12.dp, end = 12.dp, top = 4.dp), 12, c.warning, lines = 3) }
    Toggle("Centered on its point", words.centred) { change(words.copy(centred = !words.centred)) }
}
private val SIDES = Size("sides", "Sides", "6", 1.0, "")
private val CORNER = Size("radius", "Radius", "5", 1.0)
private val PEN = Size("width", "Width", "2", 0.5)
private val PENS = listOf("0", "1", "2", "5", "10") // 0 is a line without a width
private val RUBBERS = listOf("1", "2", "5", "10", "20")

@Composable
private fun Option(field: Size, text: String, onDone: () -> Unit, least: Double = field.step, onText: (String) -> Unit) {
    val number = Form.number(text)
    Row(Modifier.padding(horizontal = 6.dp, vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Label(field.label, Modifier.width(52.dp).padding(start = 6.dp))
        IconButton("minus", "Smaller ${field.label.lowercase()}", { number?.let { onText(Format.number((it - field.step).coerceAtLeast(least))) } }, size = 34.dp)
        ValueField(text, onText, "${field.label} value", Modifier.weight(1f), field.unit, number == null, onDone = onDone)
        IconButton("plus", "Larger ${field.label.lowercase()}", { number?.let { onText(Format.number(it + field.step)) } }, size = 34.dp)
    }
}
@Composable
internal fun Toggle(name: String, on: Boolean, onClick: () -> Unit) {
    val c = LocalPalette.current
    Pressable(onClick, Modifier.fillMaxWidth().height(36.dp), hint = "$name ${if (on) "on" else "off"}") {
        Row(Modifier.fillMaxWidth().padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Label(name, Modifier.weight(1f))
            Glyph(if (on) "checked" else "unchecked", c.dim, c.accent, 20.dp)
        }
    }
}

/** Asks for the size of a dimension, above the place where the keyboard comes up. */
@Composable
fun BoxScope.AskSize(work: Workspace) {
    val asking = work.scene.asking ?: return
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    key(asking) {
        var text by remember { mutableStateOf(asking.text) }
        var error by remember { mutableStateOf<String?>(null) }
        var letters by remember { mutableStateOf(false) }
        var choosing by remember { mutableStateOf(false) }
        val parameters = work.current?.parameters.orEmpty()
        fun close() { focus.clearFocus(); work.scene.asking = null }
        fun done() { error = work.scene.setDimension(text); if (error == null) focus.clearFocus() }
        BackHandler { close() }
        Panel(Modifier.align(Alignment.TopCenter).padding(top = 48.dp).width(360.dp)) {
            Heading("DIMENSION")
            Row(Modifier.padding(10.dp), Arrangement.spacedBy(6.dp), Alignment.CenterVertically) {
                ValueField(text, { text = it; error = null }, "Dimension value", Modifier.weight(1f), "", error != null, letters, focused = true, parameters = parameters.map { it.name }, onDone = ::done)
                Box {
                    IconButton("fx", "Expression", { if (parameters.isEmpty() || letters) letters = !letters else choosing = true }, lit = letters, size = 34.dp)
                    MenuPopup(choosing, { choosing = false }) {
                        for (p in parameters) MenuItem("${p.name} = ${p.value}") { choosing = false; text = if (Form.number(text) != null) p.name else text + p.name }
                        MenuLine()
                        MenuItem("Use the keyboard") { choosing = false; letters = true }
                    }
                }
                DialogButton("OK", ::done, primary = true)
                IconButton("close", "Close", ::close, size = 34.dp)
            }
            error?.let { Label(it, Modifier.padding(start = 12.dp, end = 12.dp, bottom = 10.dp), 12, c.warning, lines = 3) }
        }
    }
}

// ---- the drawing over the 3D view ---------------------------------------------------

// The order of Ink in core/sketch/Editor.h
private fun inks(c: Palette): List<Color> = when {
    c.contrast && c.dark -> listOf(0xFF4FC3FF, 0xFFFFFFFF, 0xFFE08BFF, 0xFFFFB000, 0xFFFFD400, 0xFFFFF0A0, 0xFFFFD400, 0xFFFFFFFF, 0xFFBDBDBD, 0x402AA0FF, 0xFFFF9500, 0xFFFF4040, 0xFFFFFFFF, 0xFFFFFFFF, 0xA0FFD400, 0x602AA0FF, 0xFFFFB000)
    c.contrast -> listOf(0xFF0033CC, 0xFF000000, 0xFF7A00B8, 0xFFB35900, 0xFFD00070, 0xFFFF5FB0, 0xFFD00070, 0xFF000000, 0xFF555555, 0x400033CC, 0xFFD05000, 0xFFC00000, 0xFF000000, 0xFF000000, 0x90D00070, 0x600033CC, 0xFFB35900)
    c.dark -> listOf(0xFF5EA8FF, 0xFFE8ECEF, 0xFFC98BF0, 0xFFF0A63C, 0xFF00C8FF, 0xFF8FE3FF, 0xFF38ABDF, 0xFFD5DBE1, 0xFF93A0AD, 0x3038ABDF, 0xFFFFB347, 0xFFFF5B5B, 0xFF8A97A5, 0xFFB4C0CC, 0x9000A8FF, 0x5038ABDF, 0xFFF0A63C)
    else -> listOf(0xFF1565D8, 0xFF1B1F24, 0xFF8E3FBF, 0xFFC77700, 0xFF00A2E8, 0xFF7CCBF2, 0xFF0B84BF, 0xFF30363D, 0xFF7A828C, 0x300B84BF, 0xFFE08A00, 0xFFE01B1B, 0xFF5B6570, 0xFF5B6570, 0x9000A2E8, 0x500B84BF, 0xFFC77700)
}.map(::Color).let { usual ->
    usual.toMutableList().also {
        if (c.contrast) for (i in LINES) it[i] = c.text // which are black or white, or a colour of the user
        if (c.contrast && c.warning != StrongLightError && c.warning != StrongDarkError) it[REMOVE] = c.warning
        if (!c.own) return@also
        it[SELECTED] = c.selected
        it[HOVER] = lerp(c.accent, if (c.dark) Color.Black else Color.White, 0.3f)
        it[DRAFT] = c.accent
        it[AREA_INK] = c.accent.copy(alpha = 0.19f)
        it[PICKED_AREA] = c.accent.copy(alpha = 0.56f)
        it[HOVER_AREA] = c.accent.copy(alpha = 0.31f)
        it[REMOVE] = c.warning
    }
}
private val LINES = listOf(1, 7, 12, 13)
private val StrongLightError = Color(0xFFC00000)
private val StrongDarkError = Color(0xFFFF6B6B)
private const val SELECTED = 4
private const val HOVER = 5
private const val DRAFT = 6
private const val AREA_INK = 9
private const val REMOVE = 11
private const val PICKED_AREA = 14
private const val HOVER_AREA = 15

/** Everything of the open sketch; the shapes and their places come from C++. It takes no touches. */
@Composable
fun SketchOverlay(scene: Scene3D) {
    if (scene.sketch == null && !scene.boxing) return
    val c = LocalPalette.current
    val colors = remember(c) { inks(c) }
    val paint = remember { Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER } }
    val texts = remember { arrayOfNulls<String>(1) }
    Canvas(Modifier.fillMaxSize().clipToBounds()) {
        if (scene.drawing < 0) return@Canvas // reading it draws again after every change
        val m = Native.sketchMarks(scene.handle, texts)
        val words = texts[0].orEmpty().split('\n')
        paint.textSize = 13.sp.toPx()
        paint.color = c.text.toArgb()
        val path = Path().apply { fillType = PathFillType.EvenOdd }
        val wide = if (c.contrast) 1.5f else 1f
        val dashes = PathEffect.dashPathEffect(floatArrayOf(7.dp.toPx(), 4.dp.toPx()))
        val axis = PathEffect.dashPathEffect(floatArrayOf(16.dp.toPx(), 4.dp.toPx(), 3.dp.toPx(), 4.dp.toPx()))
        var word = 0
        var i = 0
        var layer = false
        while (i + 2 < m.size) {
            val kind = m[i].toInt()
            val ink = m[i + 1].toInt()
            val n = m[i + 2].toInt()
            i += 3
            val color = colors[ink]
            fun at(k: Int) = Offset(m[i + k * 2].dp.toPx(), m[i + k * 2 + 1].dp.toPx())
            when (kind) {
                LINE, AREA -> {
                    path.reset()
                    path.fillType = PathFillType.EvenOdd
                    for (k in 0 until n) { val p = at(k); if (k == 0) path.moveTo(p.x, p.y) else path.lineTo(p.x, p.y) }
                    if (kind == LINE && ink == SELECTED) c.halo?.let { drawPath(path, it, style = Stroke((if (it.alpha < 1) 10f else 6.4f).dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)) }
                    if (kind == AREA) drawPath(path, color)
                    else drawPath(path, color, style = Stroke((WIDTHS[ink] * wide).dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round, pathEffect = if (ink == CONSTRUCTION) dashes else if (ink == CENTRE) axis else null))
                }
                LAYER -> { drawContext.canvas.saveLayer(size.toRect(), LAYER_PAINT); layer = true }
                BAND -> {
                    path.reset()
                    for (k in 1 until n) { val p = at(k); if (k == 1) path.moveTo(p.x, p.y) else path.lineTo(p.x, p.y) }
                    drawPath(path, color, style = Stroke(at(0).x, cap = StrokeCap.Round, join = StrokeJoin.Round), blendMode = if (layer) BlendMode.Clear else BlendMode.SrcOver)
                    if (layer) drawContext.canvas.restore()
                    layer = false
                }
                SPOT -> {
                    val name = words.getOrElse(word++) { "" }
                    val p = at(0)
                    if (ink != SNAP) { drawCircle(color, 3.4f.dp.toPx() * wide, p); drawCircle(c.raised, 1.5f.dp.toPx(), p) }
                    else snapSign(name, p, color)
                }
                TEXT -> {
                    val text = words.getOrElse(word++) { "" }
                    val p = at(0)
                    if (iconExists(text)) {
                        val size = 15.dp.toPx()
                        drawIcon(text, color, color, Offset(p.x - size / 2, p.y - size / 2), size)
                    } else if (text.isNotEmpty()) {
                        val w = paint.measureText(text) / 2 + 4.dp.toPx()
                        val h = 10.dp.toPx()
                        val back = if (c.dark) Color(0xD92A303A) else Color(0xD9F0F3F6)
                        drawRoundRect(back, Offset(p.x - w, p.y - h), Extent(2 * w, 2 * h), CornerRadius(3.dp.toPx()))
                        paint.color = color.toArgb()
                        drawContext.canvas.nativeCanvas.drawText(text, p.x, p.y - (paint.ascent() + paint.descent()) / 2, paint)
                    }
                }
            }
            i += n * 2
        }
    }
}
private const val LINE = 0
private const val AREA = 1
private const val SPOT = 2
private const val TEXT = 3
private const val BAND = 4
private const val LAYER = 5
private val LAYER_PAINT = androidx.compose.ui.graphics.Paint()
private const val CONSTRUCTION = 3
private const val SNAP = 10
private const val CENTRE = 16
private val WIDTHS = floatArrayOf(2f, 2f, 2f, 1.4f, 3.4f, 3.4f, 2f, 1f, 1f, 1f, 1.5f, 3.4f, 1f, 1f, 1f, 1f, 1.6f)

/** Shows what the pointer has caught: a point, the middle of a line, or a curve. */
private fun DrawScope.snapSign(name: String, p: Offset, color: Color) {
    val r = 7.dp.toPx()
    val pen = Stroke(1.8f.dp.toPx())
    when (name) {
        "point" -> drawRect(color, Offset(p.x - r * 0.8f, p.y - r * 0.8f), Extent(r * 1.6f, r * 1.6f), style = pen)
        "middle" -> drawPath(Path().apply { moveTo(p.x, p.y - r); lineTo(p.x + r, p.y + r * 0.8f); lineTo(p.x - r, p.y + r * 0.8f); close() }, color, style = pen)
        "curve" -> { drawLine(color, Offset(p.x - r * 0.7f, p.y - r * 0.7f), Offset(p.x + r * 0.7f, p.y + r * 0.7f), pen.width); drawLine(color, Offset(p.x - r * 0.7f, p.y + r * 0.7f), Offset(p.x + r * 0.7f, p.y - r * 0.7f), pen.width) }
        else -> { drawLine(color, Offset(p.x - r * 0.6f, p.y), Offset(p.x + r * 0.6f, p.y), pen.width); drawLine(color, Offset(p.x, p.y - r * 0.6f), Offset(p.x, p.y + r * 0.6f), pen.width) }
    }
}
