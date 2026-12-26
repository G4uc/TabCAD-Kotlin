package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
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
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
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
private class Handle(val key: String, val side: Int, val part: Float, val line: DoubleArray, val color: Color? = null) {
    val moves get() = color != null // the line itself moves along with the body
}

/** Arrows at the ends of an extrusion. Pulling one changes the distance, like in Fusion. */
@Composable
fun PullArrows(work: Workspace) {
    val form = work.form ?: return
    val line = work.pull ?: return
    if (!form.kind.pulls || form.values["extent"] == "all" || work.scene.frame < 0) return
    val handles = when {
        form.kind == Kind.Move || form.kind == Kind.Insert || form.kind == Kind.Svg || form.kind == Kind.Canvas -> {
            val by = MOVES.map { valueOf(form, it.first) ?: 0.0 }
            MOVES.mapIndexedNotNull { i, (key, color) ->
                // it starts as far along all the arrows as was entered
                if (line.size < 6 * i + 6) null else Handle(key, 1, 1f, DoubleArray(6) { k -> line[6 * i + k] + if (k < 3) (0 until line.size / 6).sumOf { a -> by[a] * line[6 * a + 3 + k] } else 0.0 }, color)
            }
        }
        form.kind == Kind.Rectangular -> listOfNotNull(
            Handle("distance", 1, 1f, line).takeIf { (valueOf(form, "count") ?: 1.0) > 1 },
            if (line.size < 12) null else Handle("distance2", 1, 1f, line.copyOfRange(6, 12)).takeIf { (valueOf(form, "count2") ?: 1.0) > 1 })
        form.kind == Kind.Align || form.kind == Kind.Joint -> listOf(Handle("offset", 1, 1f, line))
        form.values["direction"] == "two" -> listOf(Handle("distance", 1, 1f, line), Handle("distance2", -1, 1f, line))
        form.values["direction"] == "symmetric" -> listOf(Handle("distance", 1, 0.5f, line))
        else -> listOf(Handle("distance", 1, 1f, line))
    }
    Box(Modifier.fillMaxSize().clipToBounds()) {
        for (h in handles) key(form, h.key) { PullArrow(work, form, h, FloatArray(5).also { Native.viewSee(work.scene.handle, h.line, it) }) }
    }
}

@Composable
private fun PullArrow(work: Workspace, form: Form, handle: Handle, see: FloatArray) {
    val c = LocalPalette.current
    val value = valueOf(form, handle.key) ?: return
    val long = hypot(see[2], see[3])
    val seen = long > 0.2f * see[4] // else the view looks along the arrow, and up means more
    if (!seen && handle.moves) return // the other two arrows can be used
    val way = (if (seen) Offset(see[2] / long, see[3] / long) else Offset(0f, -1f)) * handle.side.toFloat()
    val dp = if (seen) long else see[4] // for one millimetre
    val end = Offset(see[0], see[1]) + (if (seen && !handle.moves) way * (value * handle.part * dp).toFloat() else Offset.Zero)
    val middle = end + way * 34f
    var held by remember { mutableStateOf<Offset?>(null) } // the place to touch stays under the finger while it pulls
    val state by rememberUpdatedState(Triple(value, way, dp))
    val place by rememberUpdatedState(middle)
    val now by rememberUpdatedState(handle) // its part changes with the direction
    DisposableEffect(Unit) { onDispose { work.pulling = false } }
    val color = if (held != null) c.warning else handle.color ?: c.accent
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
        awaitEachGesture {
            val down = awaitFirstDown()
            down.consume()
            val from = state.first
            var sum = Offset.Zero
            var pulls = false // a tap changes nothing
            held = place
            work.pulling = true
            try {
                while (true) {
                    val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                    val by = change.positionChange()
                    if (!change.pressed) break
                    change.consume()
                    sum += Offset(by.x / density, by.y / density)
                    pulls = pulls || sum.getDistance() > 2
                    if (!pulls) continue
                    val (_, along, scale) = state
                    val raw = from + (sum.x * along.x + sum.y * along.y) / scale / now.part
                    val step = STEPS.firstOrNull { it * scale * now.part >= 1.5 } ?: STEPS.last() // on the screen it moves without jumps
                    val next = (raw / step).roundToLong() * step
                    if (now.moves || abs(next) > 1e-6) form.values[now.key] = Format.number(next)
                }
            } finally {
                held = null
                work.pulling = false
            }
        }
    })
    if (held != null) Box(Modifier.at((middle.x + 34).dp, (middle.y - 14).dp).background(c.panel, Rounded).border(1.dp, c.line, Rounded)) { Label("${Format.number(value)} mm", Modifier.padding(8.dp, 5.dp), 13) }
    LaunchedEffect(middle.x.toInt(), middle.y.toInt()) { trace("arrow ${handle.key} ${middle.x} ${middle.y} ${way.x} ${way.y} $value") }
}
private fun valueOf(form: Form, key: String) = Form.number(form.values[key].orEmpty()) ?: form.results[key]?.takeIf { it.isFinite() }
private val MOVES = listOf("x" to Color(0xFFE0483E), "y" to Color(0xFF4CAF50), "z" to Color(0xFF3F7FE8))
private val STEPS = listOf(0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0)
