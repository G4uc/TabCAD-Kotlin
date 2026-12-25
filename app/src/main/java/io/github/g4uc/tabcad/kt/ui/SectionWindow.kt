package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Form
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Section
import io.github.g4uc.tabcad.kt.Size
import io.github.g4uc.tabcad.kt.Workspace
import kotlin.math.abs

private val DEPTH = Size("depth", "Depth", "0", 1.0, flips = true)

/** Section Analysis: looks into the part and changes nothing. */
@Composable
fun SectionWindow(work: Workspace, modifier: Modifier) {
    val section = work.current?.section
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    val planes = work.current?.browser.orEmpty().filter { it.kind == "plane" }
    var choosing by remember { mutableStateOf(false) }
    fun cut(to: Section, turn: Boolean) { work.cut(to); if (turn) work.scene.faceCut(to) }
    BackHandler(onBack = work::closeSection)
    Panel(modifier.width(286.dp)) {
        Heading("SECTION ANALYSIS")
        Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), Arrangement.spacedBy(6.dp), Alignment.CenterVertically) {
            Label("Plane", Modifier.width(76.dp))
            for (name in listOf("XY", "XZ", "YZ")) Pressable({ work.cutAlong(name) }, Modifier.weight(1f).height(34.dp), idle = c.raised, lit = section?.plane == name, border = c.line, hint = "Cut along $name") { Label(name) }
        }
        if (planes.isNotEmpty()) Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
            Label("Own plane", Modifier.width(82.dp))
            Box(Modifier.weight(1f)) {
                val own = planes.firstOrNull { it.name == section?.plane }
                Pressable({ choosing = true }, Modifier.fillMaxWidth().height(34.dp), idle = c.raised, lit = own != null, border = c.line, hint = "Cut along a construction plane") {
                    Label(own?.name ?: "Choose…", Modifier.align(Alignment.CenterStart).padding(start = 10.dp, end = 30.dp))
                    Glyph("down", c.dim, c.dim, 18.dp, Modifier.align(Alignment.CenterEnd))
                }
                MenuPopup(choosing, { choosing = false }) { for (p in planes) PictureItem(p.name, true, "plane") { choosing = false; work.cutAlong(p) } }
            }
        }
        if (section != null) key(section.plane, section.x, section.y, section.z, section.low, section.high) {
            var text by remember { mutableStateOf(Format.number(section.depth.toDouble())) }
            LaunchedEffect(section) { // Flip, or a tap on another face
                val now = Form.number(text)
                if (now != null && abs(now - section.depth) > 0.006) text = Format.number(section.depth.toDouble())
            }
            Slider(section.depth, -section.size..section.size, "Section position", { work.scene.faceCut(work.current?.section ?: section) }, 0f) {
                text = Format.number(Math.round(it * 10) / 10.0)
                cut(section.deep(text.toFloatOrNull() ?: 0f), false)
            }
            ValueRow(DEPTH, text, emptyList(), null, Form.number(text) == null, { focus.clearFocus() }) {
                text = it
                Form.number(it)?.let { value -> cut(section.deep(value.toFloat()), true) }
            }
        }
        Label("Only for looking, the part is not changed. A minus takes away from the other side. Tap a flat face${if (work.studio == null) " or a plane" else ""} to cut along it.",
            Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 11, c.dim, lines = 3)
        Row(Modifier.align(Alignment.End).padding(12.dp), Arrangement.spacedBy(8.dp)) {
            DialogButton("Flip", { section?.let { cut(it.flipped(), true) } }, enabled = section != null)
            DialogButton("Remove", { work.cut(null); work.closeSection() })
            DialogButton("OK", work::closeSection, primary = true)
        }
    }
}

/** With [middle] the line begins there and not at the left end. */
@Composable
internal fun Slider(value: Float, range: ClosedFloatingPointRange<Float>, name: String, onEnd: () -> Unit = {}, middle: Float = range.start, onChange: (Float) -> Unit) {
    val c = LocalPalette.current
    val change by rememberUpdatedState(onChange)
    val end by rememberUpdatedState(onEnd)
    val long = range.endInclusive - range.start
    if (long <= 0f) return
    Canvas(Modifier.fillMaxWidth().padding(horizontal = 12.dp).padding(top = 6.dp).height(34.dp).semantics { contentDescription = name }.pointerInput(range) {
        val edge = 10.dp.toPx()
        fun at(x: Float) = change(range.start + ((x - edge) / (size.width - 2 * edge)).coerceIn(0f, 1f) * long)
        awaitEachGesture {
            val down = awaitFirstDown()
            down.consume()
            at(down.position.x)
            drag(down.id) { it.consume(); at(it.position.x) }
            end()
        }
    }) {
        val edge = 10.dp.toPx()
        val y = size.height / 2
        fun place(v: Float) = edge + ((v - range.start) / long).coerceIn(0f, 1f) * (size.width - 2 * edge)
        val x = place(value)
        drawLine(c.line, Offset(edge, y), Offset(size.width - edge, y), 4.dp.toPx(), StrokeCap.Round)
        drawLine(c.accent, Offset(place(middle), y), Offset(x, y), 4.dp.toPx(), StrokeCap.Round)
        if (middle > range.start) drawLine(c.dim, Offset(place(middle), y - 8.dp.toPx()), Offset(place(middle), y + 8.dp.toPx()), 1.5.dp.toPx())
        drawCircle(c.accent, 9.dp.toPx(), Offset(x, y))
        drawCircle(c.panel, 4.dp.toPx(), Offset(x, y))
    }
}
