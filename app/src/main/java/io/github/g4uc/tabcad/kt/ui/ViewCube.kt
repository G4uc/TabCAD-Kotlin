package io.github.g4uc.tabcad.kt.ui

import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Scene3D
import io.github.g4uc.tabcad.kt.trace
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

private class Side(val name: String, val n: FloatArray, val u: FloatArray, val v: FloatArray)

private fun v(x: Int, y: Int, z: Int) = floatArrayOf(x.toFloat(), y.toFloat(), z.toFloat())
private fun dot(a: FloatArray, b: FloatArray) = a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
private val SIDES = listOf(
    Side("FRONT", v(0, -1, 0), v(1, 0, 0), v(0, 0, 1)), Side("BACK", v(0, 1, 0), v(-1, 0, 0), v(0, 0, 1)),
    Side("RIGHT", v(1, 0, 0), v(0, 1, 0), v(0, 0, 1)), Side("LEFT", v(-1, 0, 0), v(0, -1, 0), v(0, 0, 1)),
    Side("TOP", v(0, 0, 1), v(1, 0, 0), v(0, 1, 0)), Side("BOTTOM", v(0, 0, -1), v(1, 0, 0), v(0, -1, 0)))

/** Where one side of the cube lands on the screen: centre and two half edges. */
private class Placed(val side: Side, val facing: Float, val c: Offset, val u: Offset, val v: Offset)

private fun place(yaw: Float, pitch: Float, size: Size, s: Float): List<Placed> {
    val y = Math.toRadians(yaw.toDouble()); val p = Math.toRadians(pitch.toDouble())
    val eye = floatArrayOf((cos(p) * cos(y)).toFloat(), (cos(p) * sin(y)).toFloat(), sin(p).toFloat())
    val right = floatArrayOf((-sin(y)).toFloat(), cos(y).toFloat(), 0f)
    val up = floatArrayOf((-sin(p) * cos(y)).toFloat(), (-sin(p) * sin(y)).toFloat(), cos(p).toFloat())
    fun flat(a: FloatArray) = Offset(dot(a, right) * s, -dot(a, up) * s)
    return SIDES.map { Placed(it, dot(it.n, eye), Offset(size.width / 2, size.height / 2) + flat(it.n), flat(it.u), flat(it.v)) }.filter { it.facing > 0.02f }
}

private const val BAND = 0.6f // from here to its border a side belongs to an edge or a corner
private val ZONES = floatArrayOf(-1f, -BAND, BAND, 1f)

/** What lies under a point: a direction like (0, -1, 1) for the edge between front and top. */
private fun hit(at: Offset, faces: List<Placed>): List<Int>? {
    val (f, a, b) = faces.map { f ->
        val d = at - f.c
        val det = f.u.x * f.v.y - f.u.y * f.v.x
        Triple(f, (d.x * f.v.y - d.y * f.v.x) / det, (f.u.x * d.y - f.u.y * d.x) / det)
    }.minByOrNull { (_, a, b) -> maxOf(abs(a), abs(b)) } ?: return null
    return if (maxOf(abs(a), abs(b)) > 1.2f) null else f.side.towards(zone(a), zone(b)) // a little outside still counts
}
private fun zone(x: Float) = if (x > BAND) 1 else if (x < -BAND) -1 else 0
private fun Side.towards(a: Int, b: Int) = List(3) { (n[it] + u[it] * a + v[it] * b).toInt() }

private fun lookFrom(scene: Scene3D, d: List<Int>) {
    val flat = hypot(d[0].toFloat(), d[1].toFloat())
    val yaw = if (flat == 0f) -90f else Math.toDegrees(atan2(d[1].toDouble(), d[0].toDouble())).toFloat()
    scene.turnTo(yaw, Math.toDegrees(atan2(d[2].toDouble(), flat.toDouble())).toFloat())
}

/** Orientation cube: tap a side, an edge or a corner to look from there, drag to orbit. */
@Composable
fun ViewCube(scene: Scene3D, modifier: Modifier = Modifier) {
    val c = LocalPalette.current
    val paint = remember { Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER; typeface = Typeface.DEFAULT_BOLD } }
    var near by remember { mutableStateOf<List<Int>?>(null) } // under the pen, the mouse or a pressed finger
    Canvas(modifier.size(112.dp).semantics { contentDescription = "View cube" }
        .pointerInput(scene) {
            val half = 31.dp.toPx()
            val area = Size(size.width.toFloat(), size.height.toFloat())
            awaitPointerEventScope {
                while (true) {
                    val e = awaitPointerEvent(PointerEventPass.Initial)
                    val p = e.changes.first()
                    val away = e.type == PointerEventType.Exit || e.type == PointerEventType.Release && p.type == PointerType.Touch
                    near = if (away) null else hit(p.position, place(scene.yaw, scene.pitch, area, half))
                }
            }
        }
        .pointerInput(scene) {
            val area = Size(size.width.toFloat(), size.height.toFloat())
            detectTapGestures { at -> hit(at, place(scene.yaw, scene.pitch, area, 31.dp.toPx()))?.let { trace("cube $it"); lookFrom(scene, it) } }
        }
        .pointerInput(scene) { detectDragGestures { change, d -> change.consume(); near = null; scene.orbit(d.x / density, d.y / density) } }) {
        val s = 31.dp.toPx()
        val line = if (c.contrast) c.line else if (c.dark) Color(0xFF77859A) else Color(0xFF8D9AA8)
        paint.color = c.text.toArgb()
        paint.textSize = 12.dp.toPx()
        for (f in place(scene.yaw, scene.pitch, size, s)) {
            fun part(a0: Float, b0: Float, a1: Float, b1: Float) = Path().apply {
                fun corner(a: Float, b: Float) = f.c + f.u * a + f.v * b
                corner(a0, b0).let { moveTo(it.x, it.y) }
                for ((a, b) in listOf(a1 to b0, a1 to b1, a0 to b1)) corner(a, b).let { lineTo(it.x, it.y) }
                close()
            }
            val t = f.facing
            val whole = part(-1f, -1f, 1f, 1f)
            drawPath(whole, if (c.contrast) c.panel else if (c.dark) Color(0.27f + 0.12f * t, 0.31f + 0.12f * t, 0.37f + 0.12f * t) else Color(0.80f + 0.17f * t, 0.83f + 0.15f * t, 0.86f + 0.13f * t))
            for (i in 0..2) for (j in 0..2) if (near == f.side.towards(i - 1, j - 1)) drawPath(part(ZONES[i], ZONES[j], ZONES[i + 1], ZONES[j + 1]), c.accent, alpha = 0.55f)
            drawPath(part(-BAND, -BAND, BAND, BAND), line, alpha = 0.35f, style = Stroke(1.dp.toPx())) // shows that the border is separate
            drawPath(whole, line, style = Stroke(if (c.contrast) 2.dp.toPx() else 1.dp.toPx()))
            val canvas = drawContext.canvas.nativeCanvas
            canvas.save()
            canvas.concat(Matrix().apply { setValues(floatArrayOf(f.u.x / s, -f.v.x / s, f.c.x, f.u.y / s, -f.v.y / s, f.c.y, 0f, 0f, 1f)) })
            canvas.drawText(f.side.name, 0f, paint.textSize * 0.36f, paint)
            canvas.restore()
        }
    }
}
