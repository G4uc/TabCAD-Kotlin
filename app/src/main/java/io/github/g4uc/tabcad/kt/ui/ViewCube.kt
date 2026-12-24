package io.github.g4uc.tabcad.kt.ui

import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Scene3D
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.sin

private class Side(val name: String, val n: FloatArray, val u: FloatArray, val v: FloatArray, val yaw: Float, val pitch: Float)

private fun v(x: Int, y: Int, z: Int) = floatArrayOf(x.toFloat(), y.toFloat(), z.toFloat())
private fun dot(a: FloatArray, b: FloatArray) = a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
private val SIDES = listOf(
    Side("FRONT", v(0, -1, 0), v(1, 0, 0), v(0, 0, 1), -90f, 0f), Side("BACK", v(0, 1, 0), v(-1, 0, 0), v(0, 0, 1), 90f, 0f),
    Side("RIGHT", v(1, 0, 0), v(0, 1, 0), v(0, 0, 1), 0f, 0f), Side("LEFT", v(-1, 0, 0), v(0, -1, 0), v(0, 0, 1), 180f, 0f),
    Side("TOP", v(0, 0, 1), v(1, 0, 0), v(0, 1, 0), -90f, 90f), Side("BOTTOM", v(0, 0, -1), v(1, 0, 0), v(0, -1, 0), -90f, -90f))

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

/** Orientation cube: tap a side to look at it, drag to orbit. */
@Composable
fun ViewCube(scene: Scene3D, modifier: Modifier = Modifier) {
    val c = LocalPalette.current
    val paint = remember { Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER; typeface = Typeface.DEFAULT_BOLD } }
    Canvas(modifier.size(112.dp).semantics { contentDescription = "View cube" }
        .pointerInput(scene) {
            detectTapGestures { at ->
                for (f in place(scene.yaw, scene.pitch, Size(size.width.toFloat(), size.height.toFloat()), 31.dp.toPx())) {
                    val d = at - f.c
                    val det = f.u.x * f.v.y - f.u.y * f.v.x
                    if (abs((d.x * f.v.y - d.y * f.v.x) / det) <= 1 && abs((f.u.x * d.y - f.u.y * d.x) / det) <= 1) { scene.turnTo(f.side.yaw, f.side.pitch); break }
                }
            }
        }
        .pointerInput(scene) { detectDragGestures { change, d -> change.consume(); scene.orbit(d.x / density, d.y / density) } }) {
        val s = 31.dp.toPx()
        paint.color = c.text.toArgb()
        paint.textSize = 13.dp.toPx()
        for (f in place(scene.yaw, scene.pitch, size, s)) {
            val path = Path().apply {
                fun corner(a: Float, b: Float) = f.c + f.u * a + f.v * b
                corner(-1f, -1f).let { moveTo(it.x, it.y) }
                for ((a, b) in listOf(1f to -1f, 1f to 1f, -1f to 1f)) corner(a, b).let { lineTo(it.x, it.y) }
                close()
            }
            val t = f.facing
            drawPath(path, if (c.dark) Color(0.27f + 0.12f * t, 0.31f + 0.12f * t, 0.37f + 0.12f * t) else Color(0.80f + 0.17f * t, 0.83f + 0.15f * t, 0.86f + 0.13f * t))
            drawPath(path, if (c.dark) Color(0xFF77859A) else Color(0xFF8D9AA8), style = Stroke(1.dp.toPx()))
            val canvas = drawContext.canvas.nativeCanvas
            canvas.save()
            canvas.concat(Matrix().apply { setValues(floatArrayOf(f.u.x / s, -f.v.x / s, f.c.x, f.u.y / s, -f.v.y / s, f.c.y, 0f, 0f, 1f)) })
            canvas.drawText(f.side.name, 0f, paint.textSize * 0.36f, paint)
            canvas.restore()
        }
    }
}
