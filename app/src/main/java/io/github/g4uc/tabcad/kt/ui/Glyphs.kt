package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.unit.Dp
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/** Original line icons on a 24 x 24 grid. */
@Composable
fun Glyph(name: String, ink: Color, tint: Color, size: Dp, modifier: Modifier = Modifier) {
    Spacer(modifier.size(size).drawWithCache {
        val icon = Icon().apply { draw(name) }
        val stroke = Stroke(1.5f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        val thick = Stroke(2.6f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        val factor = this.size.minDimension / 24
        onDrawBehind {
            scale(factor, pivot = Offset.Zero) {
                drawPath(icon.fill, tint, alpha = 0.45f)
                drawPath(icon.solid, tint)
                drawPath(icon.ink, ink, style = stroke)
                drawPath(icon.accent, tint, style = thick)
            }
        }
    })
}

private class Icon {
    val ink = Path()
    val fill = Path() // light tint under the lines
    val solid = Path()
    val accent = Path()

    private fun Path.points(p: FloatArray, close: Boolean) {
        moveTo(p[0], p[1])
        for (i in 2 until p.size step 2) lineTo(p[i], p[i + 1])
        if (close) close()
    }
    private fun line(vararg p: Float) = ink.points(p, false)
    private fun shape(vararg p: Float, filled: Boolean = false) { ink.points(p, true); if (filled) fill.points(p, true) }
    private fun circle(x: Float, y: Float, r: Float, to: Path = ink) = to.addOval(Rect(Offset(x, y), r))
    private fun Path.arc(x: Float, y: Float, r: Float, start: Float, sweep: Float, move: Boolean) = arcTo(Rect(Offset(x, y), r), start, sweep, move)
    private fun eye() { ink.moveTo(2f, 12f); ink.quadraticTo(12f, 3f, 22f, 12f); ink.quadraticTo(12f, 21f, 2f, 12f) }

    fun draw(name: String) {
        when (name) {
            "block" -> { shape(12f, 3f, 20f, 7f, 12f, 11f, 4f, 7f, filled = true); shape(4f, 7f, 12f, 11f, 12f, 21f, 4f, 17f); shape(20f, 7f, 12f, 11f, 12f, 21f, 20f, 17f) }
            "cube" -> { shape(12f, 3f, 20f, 7f, 12f, 11f, 4f, 7f); shape(4f, 7f, 12f, 11f, 12f, 21f, 4f, 17f, filled = true); shape(20f, 7f, 12f, 11f, 12f, 21f, 20f, 17f) }
            "file" -> { shape(6f, 3f, 14f, 3f, 19f, 8f, 19f, 21f, 6f, 21f, filled = true); line(14f, 3f, 14f, 8f, 19f, 8f) }
            "wheel" -> { circle(12f, 12f, 3f); for ((x, y) in listOf(12f to 4f, 20f to 12f, 12f to 20f, 4f to 12f)) circle(x, y, 2f, solid) }
            "sketch" -> { shape(4f, 8f, 15f, 4f, 20f, 16f, 9f, 20f, filled = true); line(8f, 16f, 14f, 9f) }
            "extrude" -> { shape(4f, 15f, 12f, 12f, 20f, 15f, 12f, 19f, filled = true); line(12f, 12f, 12f, 3f); line(9f, 6f, 12f, 3f, 15f, 6f) }
            "revolve" -> { line(12f, 2f, 12f, 22f); val o = Rect(4f, 8f, 20f, 16f); ink.addOval(o); fill.addOval(o); line(17f, 14f, 20f, 12f, 21f, 16f) }
            "fillet" -> { ink.moveTo(4f, 20f); ink.lineTo(4f, 12f); ink.arc(12f, 12f, 8f, 180f, 90f, false); ink.lineTo(20f, 4f); accent.arc(12f, 12f, 8f, 180f, 90f, true) }
            "shell" -> { shape(4f, 6f, 20f, 6f, 20f, 20f, 4f, 20f, filled = true); shape(8f, 6f, 16f, 6f, 16f, 16f, 8f, 16f) }
            "undo" -> { line(8f, 4f, 4f, 8f, 8f, 12f); ink.moveTo(4f, 8f); ink.lineTo(14f, 8f); ink.arc(14f, 13.5f, 5.5f, -90f, 180f, false); ink.lineTo(9f, 19f) }
            "redo" -> { line(16f, 4f, 20f, 8f, 16f, 12f); ink.moveTo(20f, 8f); ink.lineTo(10f, 8f); ink.arc(10f, 13.5f, 5.5f, -90f, -180f, false); ink.lineTo(15f, 19f) }
            "save" -> { shape(4f, 4f, 16f, 4f, 20f, 8f, 20f, 20f, 4f, 20f); shape(8f, 13f, 16f, 13f, 16f, 20f, 8f, 20f, filled = true); line(8f, 4f, 8f, 8f, 14f, 8f, 14f, 4f) }
            "menu" -> { line(4f, 7f, 20f, 7f); line(4f, 12f, 20f, 12f); line(4f, 17f, 20f, 17f) }
            "plus" -> { line(12f, 5f, 12f, 19f); line(5f, 12f, 19f, 12f) }
            "minus" -> line(5f, 12f, 19f, 12f)
            "close" -> { line(7f, 7f, 17f, 17f); line(17f, 7f, 7f, 17f) }
            "fit" -> { line(4f, 9f, 4f, 4f, 9f, 4f); line(15f, 4f, 20f, 4f, 20f, 9f); line(20f, 15f, 20f, 20f, 15f, 20f); line(9f, 20f, 4f, 20f, 4f, 15f); shape(9f, 9f, 15f, 9f, 15f, 15f, 9f, 15f, filled = true) }
            "home" -> { shape(4f, 11f, 12f, 4f, 20f, 11f, 20f, 20f, 4f, 20f); shape(10f, 14f, 14f, 14f, 14f, 20f, 10f, 20f, filled = true) }
            "grid" -> for (i in listOf(4f, 12f, 20f)) { line(i, 4f, i, 20f); line(4f, i, 20f, i) }
            "eye" -> { eye(); circle(12f, 12f, 3f, solid) }
            "eyeoff" -> { eye(); line(4f, 20f, 20f, 4f) }
            "folder" -> shape(3f, 6f, 9f, 6f, 11f, 8f, 21f, 8f, 21f, 19f, 3f, 19f, filled = true)
            "sun" -> {
                circle(12f, 12f, 4f)
                for (a in 0 until 8) { val x = cos(a * PI / 4).toFloat(); val y = sin(a * PI / 4).toFloat(); line(12 + x * 7, 12 + y * 7, 12 + x * 9.5f, 12 + y * 9.5f) }
            }
            "moon" -> { ink.arc(12f, 12f, 8f, -63f, 216f, true); ink.quadraticTo(15f, 15f, 15.6f, 4.9f) }
            "down" -> line(7f, 10f, 12f, 15f, 17f, 10f)
            "right" -> line(10f, 7f, 15f, 12f, 10f, 17f)
        }
    }
}
