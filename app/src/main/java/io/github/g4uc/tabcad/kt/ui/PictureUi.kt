package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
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
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.geometry.center
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.input.pointer.PointerInputChange
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.toSize
import io.github.g4uc.tabcad.kt.Choice
import io.github.g4uc.tabcad.kt.Form
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Picture
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.Workspace
import kotlin.math.abs
import kotlin.math.roundToInt

private val ACCENT = Color(0xFF0B84E8)

/** The toolbar of the Picture tab */
@Composable
fun PictureRibbon(work: Workspace, picture: Picture, actions: Actions, modifier: Modifier) {
    val has = picture.bitmap != null
    val free = has && !picture.part.busy
    @Composable fun tool(t: Picture.Tool, glyph: String, name: String) = RibbonTool(glyph, name, { picture.tool = t }, has, has && picture.tool == t, 54.dp)
    Row(modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) {
        Group("PICTURE") { RibbonTool("folder", "Open", actions::pickPicture, width = 54.dp) }
        Divider()
        Group("EDIT") {
            tool(Picture.Tool.Look, "select", "Look")
            tool(Picture.Tool.Crop, "rectangle", "Crop")
            tool(Picture.Tool.Erase, "delete", "Erase")
            tool(Picture.Tool.Draw, "freehand", "Draw")
            tool(Picture.Tool.Measure, "measure", "Scale")
            RibbonTool("circular", "Rotate", { picture.turn(); work.trace(picture) }, has, width = 54.dp)
        }
        Divider()
        Group("USE") {
            RibbonTool("sketch", "To Sketch", work::pictureToSketch, free && !picture.tracing && (picture.outlines?.count ?: 0) > 0, width = 66.dp)
            RibbonTool("offsetplane", "On Plane", work::pictureOnPlane, free, width = 66.dp)
        }
    }
}

/** The picture in place of the 3D view, with the outlines that a sketch would get. The pen uses the tool, fingers move the picture; without the pen mode one finger uses the tool too. */
@Composable
fun BoxScope.PictureView(work: Workspace, picture: Picture, settings: Settings, actions: Actions) {
    val c = LocalPalette.current
    val penMode = settings.penMode
    val place = remember { WindowPlace(settings) }
    var area by remember { mutableStateOf(Size.Zero) }
    var zoom by remember(picture.name) { mutableFloatStateOf(1f) }
    var pan by remember(picture.name) { mutableStateOf(Offset.Zero) }
    var stroke by remember(picture) { mutableStateOf<Picture.Stroke?>(null) } // while it is drawn
    var crop by remember(picture) { mutableStateOf<Rect?>(null) }
    val bitmap = picture.bitmap
    fun scale() = zoom * minOf(area.width / (picture.width * 1.06f), area.height / (picture.height * 1.06f)).coerceAtLeast(0.001f) // of the view for one of the picture
    fun corner() = area.center + pan - Offset(picture.width.toFloat(), picture.height.toFloat()) * (scale() / 2)
    val retrace by rememberUpdatedState { work.trace(picture) }
    BackHandler { if (picture.measured.isNotEmpty()) picture.measured = emptyList() else if (picture.tool != Picture.Tool.Look) picture.tool = Picture.Tool.Look else work.closePicture() }

    Box(Modifier.fillMaxSize().background(if (c.dark) Color(0xFF20262D) else Color(0xFFB9C1C9)).clipToBounds().onSizeChanged { area = it.toSize() }.semantics { contentDescription = "Picture view" }.pointerInput(picture, penMode) {
        awaitEachGesture {
            val down = awaitFirstDown(requireUnconsumed = false)
            down.consume()
            var lead = down
            var start = down.position
            var moved = false
            var several = false
            var box = Rect.Zero // the crop when it began
            var sides = listOf(false, false, false, false) // left, top, right, bottom: those that move
            var point = -1 // of the two that are measured
            fun at(p: Offset) = (p - corner()) / scale()
            fun inside(p: Offset) = Offset(p.x.coerceIn(0f, picture.width.toFloat()), p.y.coerceIn(0f, picture.height.toFloat()))
            fun works() = picture.bitmap != null && picture.tool != Picture.Tool.Look && (lead.type != PointerType.Touch || !penMode)
            fun begin() {
                stroke = null
                crop = null
                point = -1
                moved = false
                if (!works()) return
                val p = at(start)
                val reach = (if (lead.type == PointerType.Touch) 24.dp else 14.dp).toPx() / scale()
                when (picture.tool) {
                    Picture.Tool.Erase, Picture.Tool.Draw -> stroke = Picture.Stroke(picture.tool == Picture.Tool.Erase || lead.type == PointerType.Eraser, picture.brush, listOf(p))
                    Picture.Tool.Crop -> {
                        val a = picture.area
                        val along = p.x > a.left - reach && p.x < a.right + reach
                        val beside = p.y > a.top - reach && p.y < a.bottom + reach
                        box = a
                        sides = listOf(beside && abs(p.x - a.left) < reach, along && abs(p.y - a.top) < reach, beside && abs(p.x - a.right) < reach, along && abs(p.y - a.bottom) < reach)
                    }
                    Picture.Tool.Measure -> point = picture.measured.indexOfFirst { (it - p).getDistance() < reach }
                    Picture.Tool.Look -> Unit
                }
            }
            fun go(one: PointerInputChange) {
                if (!moved && (one.position - start).getDistance() > (if (one.type != PointerType.Touch) 3.dp else 8.dp).toPx()) moved = true
                if (!works()) { if (moved) pan += one.position - one.previousPosition; return }
                val p = at(one.position)
                when (picture.tool) {
                    Picture.Tool.Erase, Picture.Tool.Draw -> stroke?.let { s ->
                        val more = (one.historical.map { at(it.position) } + p).filter { (it - s.at.last()).getDistance() > 0.7f }
                        if (more.isNotEmpty()) stroke = Picture.Stroke(s.erase, s.radius, s.at + more)
                    }
                    Picture.Tool.Crop -> if (moved) {
                        val q = inside(p)
                        val from = inside(at(start))
                        val r = if (sides.none { it }) Rect(minOf(q.x, from.x), minOf(q.y, from.y), maxOf(q.x, from.x), maxOf(q.y, from.y))
                            else Rect(if (sides[0]) q.x.coerceAtMost(box.right - 4) else box.left, if (sides[1]) q.y.coerceAtMost(box.bottom - 4) else box.top, if (sides[2]) q.x.coerceAtLeast(box.left + 4) else box.right, if (sides[3]) q.y.coerceAtLeast(box.top + 4) else box.bottom)
                        crop = Rect(r.left.roundToInt().toFloat(), r.top.roundToInt().toFloat(), r.right.roundToInt().toFloat(), r.bottom.roundToInt().toFloat())
                    }
                    Picture.Tool.Measure -> if (moved) {
                        if (point < 0) { picture.measured = listOf(inside(at(start)), inside(p)); point = 1 } else picture.measured = picture.measured.mapIndexed { i, it -> if (i == point) inside(p) else it }
                    }
                    Picture.Tool.Look -> Unit
                }
            }
            begin()
            while (true) {
                val e = awaitPointerEvent()
                val pressed = e.changes.filter { it.pressed }
                e.changes.forEach { it.consume() }
                if (picture.bitmap == null) break
                if (pressed.isEmpty()) { if (!several) e.changes.firstOrNull { it.id == lead.id }?.let(::go); break } // the way to where it was lifted
                // A resting hand does nothing once the pen is there.
                val pen = pressed.firstOrNull { it.type == PointerType.Stylus || it.type == PointerType.Eraser }
                if (pen != null && lead.type == PointerType.Touch) { lead = pen; start = pen.position; several = false; begin() }
                if (pen == null && (lead.type == PointerType.Stylus || lead.type == PointerType.Eraser)) break // it was lifted, and the hand may stay
                if (pen == null && pressed.size > 1) {
                    several = true
                    stroke = null
                    crop = null
                    val by = e.calculateZoom().let { (zoom * it).coerceIn(0.5f, 60f) / zoom }
                    val centre = e.calculateCentroid()
                    if (centre != Offset.Unspecified) pan = (pan - (centre - area.center)) * by + (centre - area.center) + e.calculatePan()
                    zoom *= by
                    continue
                }
                if (several) continue // a finger that is left over
                go(pen ?: pressed[0])
            }
            val s = stroke
            val r = crop
            stroke = null
            crop = null
            if (several || picture.bitmap == null || !works()) return@awaitEachGesture
            if (s != null) { picture.change(picture.edit.copy(strokes = picture.edit.strokes + s)); retrace() }
            else if (r != null && r.width >= 4 && r.height >= 4) { picture.change(picture.edit.copy(crop = r.takeIf { it != picture.whole })); retrace() }
            else if (picture.tool == Picture.Tool.Measure && !moved && point < 0) picture.measured = (if (picture.measured.size == 2) emptyList() else picture.measured) + inside(at(start))
        }
    }) {
        if (bitmap != null) Canvas(Modifier.fillMaxSize()) {
            val k = scale()
            val at = corner()
            val all = Size(picture.width.toFloat(), picture.height.toFloat())
            val used = crop ?: picture.area
            drawRect(Color.White, at, all * k)
            val canvas = drawContext.canvas.nativeCanvas
            canvas.save()
            canvas.translate(at.x, at.y)
            canvas.scale(k, k)
            canvas.clipRect(0f, 0f, all.width, all.height)
            val pen = android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG or android.graphics.Paint.FILTER_BITMAP_FLAG)
            if (picture.shown) {
                if (picture.shape == Picture.Shape.Light) canvas.drawColor(android.graphics.Color.GRAY) // white would not be seen on white
                canvas.drawBitmap(bitmap, 0f, 0f, pen)
                for (s in picture.edit.strokes) picture.draw(canvas, s, false)
            }
            stroke?.let { picture.draw(canvas, it, false) }
            picture.outlines?.let { o ->
                if (!picture.shown) { pen.color = 0xFF5A6570.toInt(); canvas.drawPath(o.path, pen) }
                pen.style = android.graphics.Paint.Style.STROKE
                pen.strokeWidth = 2.dp.toPx() / k
                pen.color = if (picture.tracing) 0x800B84E8.toInt() else 0xFF0B84E8.toInt()
                canvas.drawPath(o.path, pen)
            }
            canvas.restore()
            if (used != picture.whole || picture.tool == Picture.Tool.Crop) {
                val a = at + used.topLeft * k
                val b = at + used.bottomRight * k
                val end = at + Offset(all.width, all.height) * k
                val shade = Color.Black.copy(alpha = 0.5f)
                drawRect(shade, at, Size(end.x - at.x, a.y - at.y))
                drawRect(shade, Offset(at.x, b.y), Size(end.x - at.x, end.y - b.y))
                drawRect(shade, Offset(at.x, a.y), Size(a.x - at.x, b.y - a.y))
                drawRect(shade, Offset(b.x, a.y), Size(end.x - b.x, b.y - a.y))
                if (picture.tool == Picture.Tool.Crop) {
                    drawRect(ACCENT, a, Size(b.x - a.x, b.y - a.y), style = Stroke(2.dp.toPx()))
                    for (x in listOf(a.x, b.x)) for (y in listOf(a.y, b.y)) drawCircle(ACCENT, 6.dp.toPx(), Offset(x, y))
                }
            }
            if (picture.tool == Picture.Tool.Measure) {
                val m = picture.measured.map { at + it * k }
                if (m.size == 2) { drawLine(Color.White, m[0], m[1], 5.dp.toPx()); drawLine(Color(0xFFE0561B), m[0], m[1], 2.5.dp.toPx()) }
                for (p in m) { drawCircle(Color.White, 8.dp.toPx(), p); drawCircle(Color(0xFFE0561B), 6.dp.toPx(), p); drawCircle(Color.White, 1.5.dp.toPx(), p) }
            }
        }
    }
    if (bitmap == null) {
        Panel(Modifier.align(Alignment.Center)) {
            Column(Modifier.padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Glyph("picture", c.dim, c.accent, 48.dp)
                Label("Open a PNG, a photo or another picture.", Modifier.padding(top = 8.dp), 14)
                Label("Prepare it here, then use its outlines in a sketch or lay it on a plane.", Modifier.padding(top = 4.dp, bottom = 14.dp), 12, c.dim, lines = 2)
                DialogButton("Open Picture…", actions::pickPicture, primary = true)
            }
        }
        return
    }
    val hint = when (picture.tool) {
        Picture.Tool.Look -> ""
        Picture.Tool.Crop -> "Draw a rectangle around what you need, or pull its sides"
        Picture.Tool.Erase -> "Wipe away what does not belong there"
        Picture.Tool.Draw -> "Draw what is missing"
        Picture.Tool.Measure -> if (picture.measured.size < 2) "Tap two points whose distance you know" else "Enter their real distance at the right"
    }
    if (hint.isNotEmpty()) Panel(Modifier.align(Alignment.TopCenter).padding(top = 8.dp)) { Label(hint, Modifier.padding(12.dp, 8.dp)) }
    SideWindow(place, 8.dp) { PicturePanel(work, picture, Modifier.aboveKeyboard()) }
    Panel(Modifier.align(Alignment.BottomStart).padding(8.dp)) {
        Row(Modifier.padding(horizontal = 4.dp, vertical = 2.dp)) {
            IconButton("fit", "Fit", { zoom = 1f; pan = Offset.Zero })
            IconButton("plus", "Zoom in", { val by = (zoom * 1.3f).coerceAtMost(60f) / zoom; zoom *= by; pan *= by })
            IconButton("minus", "Zoom out", { val by = (zoom / 1.3f).coerceAtLeast(0.5f) / zoom; zoom *= by; pan *= by })
        }
    }
}

private val SHAPES_OF = Choice("shape", "Trace", listOf("Dark" to "Dark on Light", "Light" to "Light on Dark", "Solid" to "Not Transparent"))

@Composable
private fun PicturePanel(work: Workspace, picture: Picture, modifier: Modifier) {
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    val note = Modifier.padding(start = 12.dp, end = 12.dp, top = 4.dp)
    fun again() = work.trace(picture)
    @Composable fun amount(name: String, value: String) = Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp)) { Label(name, Modifier.weight(1f)); Label(value, color = c.dim) }
    Panel(modifier.width(270.dp)) {
        Heading("PICTURE")
        Column(Modifier.heightIn(max = 560.dp).verticalScroll(rememberScrollState()).padding(bottom = 10.dp)) {
            Label(picture.name, note, 12, c.dim, lines = 2)
            if (picture.tool == Picture.Tool.Erase || picture.tool == Picture.Tool.Draw) {
                amount("Brush", "${Format.number((2 * picture.brush * picture.edit.mm * 10).roundToInt() / 10.0)} mm")
                Slider(picture.brush, 1f..maxOf(picture.width, picture.height) / 12f, "Brush") { picture.brush = it }
            }
            if (picture.tool == Picture.Tool.Crop) DialogButton("Whole Picture", { picture.change(picture.edit.copy(crop = null)); again() }, Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), enabled = picture.edit.crop != null)
            if (picture.tool == Picture.Tool.Measure && picture.measured.size == 2) {
                val long = (picture.measured[0] - picture.measured[1]).getDistance()
                SizeField("Distance", "Real distance", long * picture.edit.mm, picture) { if (long > 0) picture.change(picture.edit.copy(mm = it / long)); focus.clearFocus() }
            }
            SizeField("Width", "Picture width", picture.area.width * picture.edit.mm, picture) { picture.change(picture.edit.copy(mm = it / picture.area.width)); focus.clearFocus() }
            Label("${Format.number((picture.area.width * picture.edit.mm * 100).roundToInt() / 100.0)} x ${Format.number((picture.area.height * picture.edit.mm * 100).roundToInt() / 100.0)} mm", note, 11, c.dim)
            Label("OUTLINES", Modifier.padding(start = 12.dp, top = 12.dp), 11, c.dim, bold = true)
            ChoiceRow(SHAPES_OF, picture.shape.name) { picture.shape = Picture.Shape.valueOf(it); again() }
            Toggle("Automatic threshold", picture.level < 0) { picture.level = if (picture.level < 0) picture.outlines?.level ?: 128f else -1f; again() }
            val level = if (picture.level < 0) picture.outlines?.level ?: 128f else picture.level
            amount("Threshold", "${(level / 2.55f).roundToInt()} %")
            Slider(level, 1f..254f, "Threshold") { picture.level = it; again() }
            amount("Smoothness", Format.number((picture.smooth * 10).roundToInt() / 10.0))
            Slider(picture.smooth, 0.5f..8f, "Smoothness") { picture.smooth = it; again() }
            amount("Leave out specks", "${picture.speck.roundToInt()} px")
            Slider(picture.speck, 2f..1000f, "Specks") { picture.speck = it; again() }
            Toggle("Show picture", picture.shown) { picture.shown = !picture.shown }
            val o = picture.outlines
            Label(if (o == null) "Looking for outlines…" else if (o.count == 0) "No outlines. Move the threshold." else "${o.count} outline${if (o.count == 1) "" else "s"}, ${o.curves} curves", note, 12, if (o?.count == 0) c.warning else c.text, lines = 2)
            if (o != null && (o.full || o.curves > 800)) Label(if (o.full) "There are too many, so the smallest are left out. Smooth more, or leave out larger specks." else "A sketch with so many curves is slow. Smooth more, or leave out larger specks.", note, 11, c.warning, lines = 4)
        }
    }
}

/** A length that changes the scale of the whole picture once it is entered */
@Composable
private fun SizeField(label: String, name: String, now: Double, picture: Picture, onChange: (Double) -> Unit) {
    val shown = Format.number(now)
    var text by remember(shown, picture.edit) { mutableStateOf(shown) }
    val value = Form.number(text)?.takeIf { it in 0.1..10000.0 }
    Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Label(label, Modifier.width(80.dp))
        ValueField(text, { text = it }, name, Modifier.weight(1f), "mm", value == null, onDone = { if (value != null && text != shown) onChange(value) })
    }
}
