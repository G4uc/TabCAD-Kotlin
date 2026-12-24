package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Form
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Kind
import io.github.g4uc.tabcad.kt.Native
import io.github.g4uc.tabcad.kt.Workspace
import io.github.g4uc.tabcad.kt.trace
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.roundToLong

/** A size that an arrow changes. [side] is -1 when it points the other way; the end moves by [part] of the size. */
private class Handle(val key: String, val side: Int, val part: Float)

/** Arrows at the ends of an extrusion. Pulling one changes the distance, like in Fusion. */
@Composable
fun PullArrows(work: Workspace) {
    val form = work.form ?: return
    val line = work.pull ?: return
    if (form.kind != Kind.Extrude || form.values["extent"] == "all" || work.scene.frame < 0) return
    val see = FloatArray(5).also { Native.viewSee(work.scene.handle, line, it) }
    val handles = when (form.values["direction"]) {
        "two" -> listOf(Handle("distance", 1, 1f), Handle("distance2", -1, 1f))
        "symmetric" -> listOf(Handle("distance", 1, 0.5f))
        else -> listOf(Handle("distance", 1, 1f))
    }
    Box(Modifier.fillMaxSize().clipToBounds()) { for (h in handles) key(form, h.key) { PullArrow(form, h, see) } }
}

@Composable
private fun PullArrow(form: Form, handle: Handle, see: FloatArray) {
    val c = LocalPalette.current
    val text = form.values[handle.key].orEmpty()
    val value = Form.number(text) ?: form.results[handle.key]?.takeIf { it.isFinite() } ?: return
    val long = hypot(see[2], see[3])
    val seen = long > 0.2f * see[4] // else the view looks along the arrow, and up means more
    val way = (if (seen) Offset(see[2] / long, see[3] / long) else Offset(0f, -1f)) * handle.side.toFloat()
    val dp = if (seen) long else see[4] // for one millimetre
    val end = Offset(see[0], see[1]) + (if (seen) way * (value * handle.part * dp).toFloat() else Offset.Zero)
    val middle = end + way * 34f
    var held by remember { mutableStateOf<Offset?>(null) } // the place to touch stays under the finger while it pulls
    val state by rememberUpdatedState(Triple(value, way, dp))
    val color = if (held != null) c.warning else c.accent
    Canvas(Modifier.fillMaxSize()) {
        fun at(p: Offset) = Offset(p.x.dp.toPx(), p.y.dp.toPx())
        val across = Offset(-way.y, way.x)
        val tip = end + way * 52f
        drawCircle(color, 3.dp.toPx(), at(end))
        drawLine(color, at(end), at(end + way * 36f), 5.dp.toPx(), StrokeCap.Round)
        val a = at(tip)
        val b = at(end + way * 32f + across * 10f)
        val d = at(end + way * 32f - across * 10f)
        drawPath(Path().apply { moveTo(a.x, a.y); lineTo(b.x, b.y); lineTo(d.x, d.y); close() }, color)
    }
    val touch = held ?: middle
    Box(Modifier.at((touch.x - 30).dp, (touch.y - 30).dp).size(60.dp).semantics { contentDescription = "Pull ${handle.key}" }.pointerInput(Unit) {
        var from = 0.0
        var sum = Offset.Zero
        detectDragGestures(onDragStart = { from = state.first; sum = Offset.Zero; held = middle }, onDragEnd = { held = null }, onDragCancel = { held = null }) { change, by ->
            change.consume()
            sum += Offset(by.x / density, by.y / density)
            val (_, along, scale) = state
            val raw = from + (sum.x * along.x + sum.y * along.y) / scale / handle.part
            val step = STEPS.firstOrNull { it * scale * handle.part >= 3 } ?: STEPS.last()
            val next = (raw / step).roundToLong() * step
            if (abs(next) > 1e-6) form.values[handle.key] = Format.number(next)
        }
    })
    if (held != null) Box(Modifier.at((middle.x + 34).dp, (middle.y - 14).dp).background(c.panel, Rounded).border(1.dp, c.line, Rounded)) { Label("${Format.number(value)} mm", Modifier.padding(8.dp, 5.dp), 13) }
    LaunchedEffect(middle.x.toInt(), middle.y.toInt()) { trace("arrow ${handle.key} ${middle.x} ${middle.y} ${way.x} ${way.y} $value") }
}
private val STEPS = listOf(0.01, 0.05, 0.1, 0.5, 1.0, 5.0, 10.0, 50.0, 100.0)
