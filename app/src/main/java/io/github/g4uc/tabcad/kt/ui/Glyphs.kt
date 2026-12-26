package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.withTransform
import androidx.compose.ui.unit.Dp
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/** Original line icons on a 24 x 24 grid. */
@Composable
fun Glyph(name: String, ink: Color, tint: Color, size: Dp, modifier: Modifier = Modifier) {
    Spacer(modifier.size(size).drawBehind { drawIcon(name, ink, tint, Offset.Zero, this.size.minDimension) })
}

private val icons = HashMap<String, Icon>() // UI thread only
private val stroke = Stroke(1.5f, cap = StrokeCap.Round, join = StrokeJoin.Round)
private val thick = Stroke(2.6f, cap = StrokeCap.Round, join = StrokeJoin.Round)

fun DrawScope.drawIcon(name: String, ink: Color, tint: Color, at: Offset, size: Float) {
    val icon = icons.getOrPut(name) { Icon().apply { draw(name) } }
    withTransform({ translate(at.x, at.y); scale(size / 24, size / 24, Offset.Zero) }) {
        drawPath(icon.fill, tint, alpha = 0.45f)
        drawPath(icon.solid, tint)
        drawPath(icon.ink, ink, style = stroke)
        drawPath(icon.accent, tint, style = thick)
    }
}
/** Constraints stand in a sketch as small icons. */
fun iconExists(name: String) = name in CONSTRAINT_ICONS
private val CONSTRAINT_ICONS = setOf("coincident", "horizontal", "vertical", "parallel", "perpendicular", "equal", "tangent", "midpoint", "symmetric", "collinear", "concentric", "fix")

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
    private fun ends(vararg p: Float) { for (i in p.indices step 2) circle(p[i], p[i + 1], 1.9f, solid) }
    private fun eye() { ink.moveTo(2f, 12f); ink.quadraticTo(12f, 3f, 22f, 12f); ink.quadraticTo(12f, 21f, 2f, 12f) }

    fun draw(name: String) {
        when (name) {
            "block" -> { shape(12f, 3f, 20f, 7f, 12f, 11f, 4f, 7f, filled = true); shape(4f, 7f, 12f, 11f, 12f, 21f, 4f, 17f); shape(20f, 7f, 12f, 11f, 12f, 21f, 20f, 17f) }
            "cube" -> { shape(12f, 3f, 20f, 7f, 12f, 11f, 4f, 7f); shape(4f, 7f, 12f, 11f, 12f, 21f, 4f, 17f, filled = true); shape(20f, 7f, 12f, 11f, 12f, 21f, 20f, 17f) }
            "file" -> { shape(6f, 3f, 14f, 3f, 19f, 8f, 19f, 21f, 6f, 21f, filled = true); line(14f, 3f, 14f, 8f, 19f, 8f) }
            "wheel" -> { circle(12f, 12f, 3f); for ((x, y) in listOf(12f to 4f, 20f to 12f, 12f to 20f, 4f to 12f)) circle(x, y, 2f, solid) }
            "sketch" -> { // a pencil on a sheet of paper
                fill.points(floatArrayOf(3f, 3f, 16f, 3f, 16f, 21f, 3f, 21f), true); line(16f, 5f, 16f, 3f, 3f, 3f, 3f, 21f, 16f, 21f, 16f, 17f)
                line(6f, 7f, 12f, 7f); line(6f, 11f, 9f, 11f)
                solid.points(floatArrayOf(19f, 5f, 22f, 8f, 12.5f, 17.5f, 8.5f, 18.5f, 9.5f, 14.5f), true); shape(19f, 5f, 22f, 8f, 12.5f, 17.5f, 8.5f, 18.5f, 9.5f, 14.5f); line(17f, 7f, 20f, 10f)
            }
            "extrude" -> { shape(4f, 15f, 12f, 12f, 20f, 15f, 12f, 19f, filled = true); line(12f, 12f, 12f, 3f); line(9f, 6f, 12f, 3f, 15f, 6f) }
            "revolve" -> { // a profile beside its axis, and the way round
                for (y in listOf(2f, 8f, 14f, 20f)) line(6f, y, 6f, y + 2.5f)
                shape(10f, 5f, 19f, 5f, 19f, 9f, 14f, 9f, 14f, 13f, 10f, 13f, filled = true)
                accent.addArc(Rect(2f, 13f, 20f, 21f), 200f, -190f); accent.points(floatArrayOf(16.6f, 15.6f, 19.8f, 16.4f, 21.6f, 19.6f), false)
            }
            "fillet" -> { ink.moveTo(4f, 20f); ink.lineTo(4f, 12f); ink.arc(12f, 12f, 8f, 180f, 90f, false); ink.lineTo(20f, 4f); accent.arc(12f, 12f, 8f, 180f, 90f, true) }
            "shell" -> { shape(4f, 6f, 20f, 6f, 20f, 20f, 4f, 20f, filled = true); shape(8f, 6f, 16f, 6f, 16f, 16f, 8f, 16f) }
            "drawing" -> { shape(3f, 5f, 21f, 5f, 21f, 19f, 3f, 19f, filled = true); line(12f, 19f, 12f, 15f, 21f, 15f); line(6f, 8f, 13f, 8f, 13f, 12f, 6f, 12f, 6f, 8f); circle(17f, 10f, 2f) }
            "render" -> { circle(11f, 13f, 7.5f); circle(11f, 13f, 7.5f, fill); circle(8.5f, 10.5f, 1.8f, solid); accent.points(floatArrayOf(18f, 3f, 18f, 7f), false); accent.points(floatArrayOf(16f, 5f, 20f, 5f), false) }
            "picture" -> { shape(3f, 5f, 21f, 5f, 21f, 19f, 3f, 19f); shape(4f, 18f, 9.5f, 11f, 13f, 15f, 15.5f, 12.5f, 20f, 18f, filled = true); circle(16.5f, 8.8f, 1.7f, solid) }
            "grip" -> for (x in listOf(9f, 15f)) for (y in listOf(7f, 12f, 17f)) circle(x, y, 1.3f, solid)
            "dock" -> { shape(3f, 5f, 21f, 5f, 21f, 19f, 3f, 19f); solid.points(floatArrayOf(14f, 7f, 19f, 7f, 19f, 17f, 14f, 17f), true); line(5.5f, 12f, 11f, 12f); line(8.5f, 9.5f, 11f, 12f, 8.5f, 14.5f) }
            "print" -> { line(4f, 20f, 4f, 4f, 20f, 4f, 20f, 20f); line(2f, 20f, 22f, 20f); solid.points(floatArrayOf(10f, 4f, 14f, 4f, 12f, 9f), true); shape(8f, 13f, 16f, 13f, 16f, 20f, 8f, 20f, filled = true); line(8f, 16.5f, 16f, 16.5f) }
            "paper" -> { shape(5f, 3f, 14f, 3f, 19f, 8f, 19f, 21f, 5f, 21f, filled = true); line(14f, 3f, 14f, 8f, 19f, 8f) }
            "share" -> { circle(18f, 5f, 2.6f, solid); circle(6f, 12f, 2.6f, solid); circle(18f, 19f, 2.6f, solid); line(18f, 5f, 6f, 12f, 18f, 19f) }
            "move" -> { line(12f, 3f, 12f, 21f); line(3f, 12f, 21f, 12f); line(9f, 6f, 12f, 3f, 15f, 6f); line(9f, 18f, 12f, 21f, 15f, 18f); line(6f, 9f, 3f, 12f, 6f, 15f); line(18f, 9f, 21f, 12f, 18f, 15f); circle(12f, 12f, 2.6f, solid) }
            "thread" -> { shape(6f, 2f, 18f, 2f, 18f, 7f, 6f, 7f, filled = true); line(8f, 7f, 8f, 21f, 10f, 22.5f, 14f, 22.5f, 16f, 21f, 16f, 7f); for (y in listOf(9f, 12.5f, 16f)) accent.points(floatArrayOf(7f, y + 2.5f, 17f, y), false) }
            "measure" -> { shape(3f, 16f, 16f, 3f, 21f, 8f, 8f, 21f, filled = true); line(6f, 13f, 8f, 15f); line(8.5f, 10.5f, 11.5f, 13.5f); line(11f, 8f, 13f, 10f); line(13.5f, 5.5f, 16.5f, 8.5f) }
            "chamfer" -> { line(4f, 20f, 4f, 12f); line(12f, 4f, 20f, 4f); accent.points(floatArrayOf(4f, 12f, 12f, 4f), false) }
            "sweep" -> { ink.moveTo(6f, 19f); ink.cubicTo(6f, 9f, 18f, 15f, 18f, 5f); circle(6f, 18.5f, 3.2f, fill); circle(6f, 18.5f, 3.2f); circle(18f, 5.5f, 3.2f, fill); circle(18f, 5.5f, 3.2f) }
            "loft" -> { shape(3f, 20f, 21f, 20f, 18f, 16f, 6f, 16f, filled = true); circle(12f, 6f, 3f, fill); circle(12f, 6f, 3f); line(3f, 20f, 9f, 6f); line(21f, 20f, 15f, 6f) }
            "fx" -> { ink.moveTo(11f, 5f); ink.quadraticTo(8f, 4f, 7.5f, 8f); ink.lineTo(6f, 17f); ink.quadraticTo(5.4f, 20f, 3f, 19f); line(4f, 10f, 10f, 10f); accent.points(floatArrayOf(13f, 11f, 20f, 19f), false); accent.points(floatArrayOf(20f, 11f, 13f, 19f), false) }
            "flip" -> { line(8f, 20f, 8f, 5f); line(5f, 8f, 8f, 5f, 11f, 8f); line(16f, 4f, 16f, 19f); line(13f, 16f, 16f, 19f, 19f, 16f) }
            "check" -> accent.points(floatArrayOf(5f, 13f, 10f, 18f, 19f, 6f), false)
            "checked" -> { shape(4f, 4f, 20f, 4f, 20f, 20f, 4f, 20f, filled = true); accent.points(floatArrayOf(8f, 12f, 11f, 15.5f, 16.5f, 8f), false) }
            "unchecked" -> shape(4f, 4f, 20f, 4f, 20f, 20f, 4f, 20f)
            "delete" -> { line(4f, 7f, 20f, 7f); line(9f, 7f, 9f, 4f, 15f, 4f, 15f, 7f); shape(6f, 7f, 18f, 7f, 17f, 21f, 7f, 21f, filled = true); line(10f, 11f, 10f, 17f); line(14f, 11f, 14f, 17f) }
            "edit" -> { shape(5f, 19f, 6f, 15f, 16f, 5f, 19f, 8f, 9f, 18f, filled = true); line(14f, 7f, 17f, 10f) }
            "warning" -> { shape(12f, 4f, 21f, 20f, 3f, 20f, filled = true); line(12f, 10f, 12f, 15f); circle(12f, 17.6f, 0.5f) }
            "first" -> { shape(19f, 5f, 19f, 19f, 9f, 12f, filled = true); line(6f, 5f, 6f, 19f) }
            "last" -> { shape(5f, 5f, 5f, 19f, 15f, 12f, filled = true); line(18f, 5f, 18f, 19f) }
            "back" -> shape(16f, 5f, 16f, 19f, 7f, 12f, filled = true)
            "next" -> shape(8f, 5f, 8f, 19f, 17f, 12f, filled = true)
            // sketch tools
            "select" -> shape(6f, 3f, 6f, 19f, 10f, 15.5f, 13f, 21f, 15.5f, 19.8f, 12.7f, 14.5f, 18f, 14f, filled = true)
            "line" -> { line(5f, 19f, 19f, 5f); ends(5f, 19f, 19f, 5f) }
            "rectangle" -> { shape(4f, 6f, 20f, 6f, 20f, 18f, 4f, 18f, filled = true); ends(4f, 18f, 20f, 6f) }
            "circle" -> { circle(12f, 12f, 8.5f, fill); circle(12f, 12f, 8.5f); ends(12f, 12f) }
            "circle2" -> { circle(12f, 12f, 8.5f, fill); circle(12f, 12f, 8.5f); ends(3.5f, 12f, 20.5f, 12f) }
            "circle3" -> { circle(12f, 12f, 8.5f, fill); circle(12f, 12f, 8.5f); ends(12f, 3.5f, 4.6f, 16.2f, 19.4f, 16.2f) }
            "rectanglemiddle" -> { shape(4f, 6f, 20f, 6f, 20f, 18f, 4f, 18f, filled = true); ends(12f, 12f, 20f, 6f) }
            "rectangleturned" -> { shape(8f, 3f, 21f, 10f, 16f, 21f, 3f, 14f, filled = true); ends(3f, 14f, 16f, 21f, 21f, 10f) }
            "arcmiddle" -> { ink.arc(5f, 19f, 14f, 270f, 90f, true); ends(5f, 19f, 5f, 5f, 19f, 19f) }
            "polygonside" -> { shape(7.5f, 4f, 16.5f, 4f, 21f, 12f, 16.5f, 20f, 7.5f, 20f, 3f, 12f, filled = true); circle(12f, 12f, 7.8f); ends(12f, 12f, 12f, 4f) }
            "text" -> { line(4f, 7f, 4f, 4f, 20f, 4f, 20f, 7f); line(12f, 4f, 12f, 20f); line(8.5f, 20f, 15.5f, 20f) }
            "arc" -> { ink.arc(12f, 17f, 9f, 180f, 180f, true); ends(3f, 17f, 21f, 17f, 12f, 8f) }
            "polygon" -> { shape(7.5f, 4f, 16.5f, 4f, 21f, 12f, 16.5f, 20f, 7.5f, 20f, 3f, 12f, filled = true); ends(12f, 12f) }
            "slot" -> { for (p in listOf(ink, fill)) { p.moveTo(8f, 7f); p.lineTo(16f, 7f); p.arc(16f, 12f, 5f, -90f, 180f, false); p.lineTo(8f, 17f); p.arc(8f, 12f, 5f, 90f, 180f, false); p.close() }; ends(8f, 12f, 16f, 12f) }
            "ellipse" -> { ink.addOval(Rect(2.5f, 6f, 21.5f, 18f)); fill.addOval(Rect(2.5f, 6f, 21.5f, 18f)); ends(12f, 12f, 21.5f, 12f, 12f, 6f) }
            "spline" -> { ink.moveTo(3f, 17f); ink.cubicTo(6f, 5f, 9f, 5f, 12f, 12f); ink.cubicTo(15f, 19f, 18f, 19f, 21f, 7f); ends(3f, 17f, 12f, 12f, 21f, 7f) }
            "offset" -> { shape(8f, 8f, 16f, 8f, 16f, 16f, 8f, 16f, filled = true); accent.points(floatArrayOf(3f, 3f, 21f, 3f, 21f, 21f, 3f, 21f), true) }
            "offsetone" -> { line(4f, 20f, 4f, 9f, 20f, 9f, 20f, 20f); accent.points(floatArrayOf(4f, 4f, 20f, 4f), false) }
            "importsvg" -> { ink.moveTo(3f, 20f); ink.cubicTo(5f, 12f, 11f, 21f, 13f, 14f); ink.cubicTo(14.5f, 10f, 18f, 12f, 21f, 20f); ends(3f, 20f, 21f, 20f); accent.points(floatArrayOf(12f, 2.5f, 12f, 9.5f), false); accent.points(floatArrayOf(8.5f, 6f, 12f, 9.5f, 15.5f, 6f), false) }
            "freehand" -> { // a wavy line behind a pen
                line(2f, 20f, 4f, 15f, 7f, 14f, 8.5f, 17f, 7.5f, 20f, 9.5f, 21.5f, 13f, 20f)
                solid.points(floatArrayOf(18f, 3f, 21f, 6f, 14.5f, 14.5f, 11f, 16f, 11.5f, 12f), true); shape(18f, 3f, 21f, 6f, 14.5f, 14.5f, 11f, 16f, 11.5f, 12f)
            }
            "eraser" -> { shape(8.5f, 19.5f, 3.5f, 14.5f, 14f, 4f, 20.5f, 10.5f, 11.5f, 19.5f, filled = true); line(9f, 9f, 15.5f, 15.5f); line(8.5f, 19.5f, 21f, 19.5f) }
            "point" -> { line(12f, 5f, 12f, 19f); line(5f, 12f, 19f, 12f); circle(12f, 12f, 3f, solid) }
            "project" -> { shape(3f, 17f, 14f, 14f, 21f, 18f, 10f, 21f, filled = true); line(5f, 6f, 19f, 5f); accent.points(floatArrayOf(6f, 17f, 17f, 16.5f), false); line(6f, 9f, 6f, 13f); line(18f, 8f, 18f, 13f) }
            "trim" -> { circle(7f, 18f, 2.6f); circle(17f, 18f, 2.6f); line(8.6f, 16f, 16f, 4f); line(15.4f, 16f, 8f, 4f) }
            "pattern" -> { for (x in listOf(3f, 14f)) for (y in listOf(3f, 14f)) shape(x, y, x + 7f, y, x + 7f, y + 7f, x, y + 7f, filled = x == 3f && y == 14f) }
            "circular" -> { circle(12f, 12f, 1.6f, solid); for (i in 0 until 6) { val a = Math.toRadians(60.0 * i - 90); val x = 12f + 8f * cos(a).toFloat(); val y = 12f + 8f * sin(a).toFloat(); if (i == 0) circle(x, y, 2.7f, fill); circle(x, y, 2.7f) } }
            "combine" -> { circle(9f, 9.5f, 6f, fill); circle(15f, 14.5f, 6f, fill); circle(9f, 9.5f, 6f); circle(15f, 14.5f, 6f) }
            "split" -> { shape(3f, 6f, 10f, 6f, 10f, 18f, 3f, 18f, filled = true); shape(14f, 6f, 21f, 6f, 21f, 18f, 14f, 18f); accent.points(floatArrayOf(12f, 2.5f, 12f, 21.5f), false) }
            "insert" -> { shape(4f, 13f, 20f, 13f, 20f, 21f, 4f, 21f, filled = true); accent.points(floatArrayOf(12f, 2.5f, 12f, 10.5f), false); accent.points(floatArrayOf(8.5f, 7f, 12f, 10.5f, 15.5f, 7f), false) }
            "align" -> { shape(3f, 13f, 21f, 13f, 21f, 21f, 3f, 21f, filled = true); shape(8f, 4f, 16f, 4f, 16f, 11f, 8f, 11f); accent.points(floatArrayOf(12f, 2f, 12f, 22f), false) }
            "newcomponent" -> { shape(3f, 9f, 10f, 5f, 17f, 9f, 17f, 17f, 10f, 21f, 3f, 17f, filled = true); line(3f, 9f, 10f, 13f, 17f, 9f); line(10f, 13f, 10f, 21f); accent.points(floatArrayOf(19f, 2.5f, 19f, 8.5f), false); accent.points(floatArrayOf(16f, 5.5f, 22f, 5.5f), false) }
            "ground" -> { shape(7f, 3f, 17f, 3f, 17f, 11f, 7f, 11f, filled = true); line(12f, 11f, 12f, 15f); accent.points(floatArrayOf(4f, 15.5f, 20f, 15.5f), false); line(6f, 21f, 9f, 16f); line(11f, 21f, 14f, 16f); line(16f, 21f, 19f, 16f) }
            "rigidgroup" -> { shape(3f, 4f, 10f, 4f, 10f, 11f, 3f, 11f, filled = true); shape(14f, 13f, 21f, 13f, 21f, 20f, 14f, 20f, filled = true); accent.points(floatArrayOf(10f, 11f, 14f, 13f), false); line(17.5f, 4f, 17.5f, 10f); line(6.5f, 14f, 6.5f, 20f, 11f, 20f); line(13f, 4f, 17.5f, 4f) }
            "joint" -> { shape(3f, 13f, 13f, 13f, 13f, 21f, 3f, 21f, filled = true); line(13f, 17f, 17f, 13f, 21f, 4f, 15f, 4f, 11f, 13f); circle(12f, 12.5f, 2.6f, solid) }
            "asbuilt" -> { shape(3f, 8f, 12f, 8f, 12f, 20f, 3f, 20f, filled = true); shape(12f, 11f, 21f, 11f, 21f, 17f, 12f, 17f); circle(12f, 14f, 2.6f, solid); accent.points(floatArrayOf(14f, 4.5f, 16.5f, 7f, 21f, 2.5f), false) }
            "jointorigin" -> { circle(12f, 13f, 5f); circle(12f, 13f, 2f, solid); line(12f, 21f, 12f, 19f); line(3f, 13f, 6f, 13f); line(18f, 13f, 21f, 13f); accent.points(floatArrayOf(12f, 9f, 12f, 2f), false) }
            "drive" -> { circle(7f, 17f, 3f, fill); circle(7f, 17f, 3f); line(9f, 14.8f, 18f, 5f); accent.arc(7f, 17f, 13f, -75f, 55f, true); circle(18.5f, 4.5f, 2f, solid) }
            "motionlink" -> { circle(7.5f, 9f, 5f, fill); circle(7.5f, 9f, 5f); circle(17f, 15.5f, 4f); circle(7.5f, 9f, 1.4f, solid); circle(17f, 15.5f, 1.4f, solid); accent.arc(12f, 12f, 10f, 100f, 60f, true); accent.arc(12f, 12f, 10f, -70f, 50f, true) }
            "contact" -> { shape(3f, 7f, 11f, 7f, 11f, 18f, 3f, 18f, filled = true); shape(13f, 7f, 21f, 7f, 21f, 18f, 13f, 18f); accent.points(floatArrayOf(12f, 3f, 12f, 21.5f), false) }
            "interference" -> { shape(3f, 4f, 14f, 4f, 14f, 15f, 3f, 15f); shape(9f, 9f, 21f, 9f, 21f, 20f, 9f, 20f); solid.points(floatArrayOf(9f, 9f, 14f, 9f, 14f, 15f, 9f, 15f), true) }
            "partslist" -> { shape(3f, 4f, 21f, 4f, 21f, 20f, 3f, 20f); fill.points(floatArrayOf(3f, 4f, 21f, 4f, 21f, 9f, 3f, 9f), true); line(3f, 9f, 21f, 9f); line(3f, 14.5f, 21f, 14.5f); line(8.5f, 4f, 8.5f, 20f) }
            "exploded" -> { shape(8.5f, 9f, 15.5f, 9f, 15.5f, 15f, 8.5f, 15f, filled = true); shape(8.5f, 2.5f, 15.5f, 2.5f, 15.5f, 5.5f, 8.5f, 5.5f); shape(8.5f, 18.5f, 15.5f, 18.5f, 15.5f, 21.5f, 8.5f, 21.5f); accent.points(floatArrayOf(5f, 9f, 5f, 3f), false); accent.points(floatArrayOf(19f, 15f, 19f, 21f), false) }
            "section" -> { shape(4f, 8f, 13f, 4f, 13f, 17f, 4f, 21f, filled = true); line(13f, 7f, 20f, 7f, 20f, 18f, 13f, 14f); line(6f, 12f, 11f, 9.8f); line(6f, 16f, 11f, 13.8f) }
            "plane" -> shape(3f, 17f, 9f, 7f, 21f, 7f, 15f, 17f, filled = true)
            "offsetplane" -> { line(3f, 20f, 8f, 13f, 21f, 13f, 16f, 20f, 3f, 20f); shape(3f, 11f, 8f, 4f, 21f, 4f, 16f, 11f, filled = true); accent.points(floatArrayOf(12f, 16.5f, 12f, 8f), false) }
            "angleplane" -> { line(3f, 20f, 21f, 20f); shape(4f, 19f, 9f, 5f, 20f, 3f, 15f, 17f, filled = true); accent.arc(4f, 20f, 9f, -40f, 40f, true) }
            "midplane" -> { line(4f, 4f, 4f, 20f); line(20f, 4f, 20f, 20f); shape(9.5f, 7f, 14.5f, 3f, 14.5f, 17f, 9.5f, 21f, filled = true) }
            "tangentplane" -> { circle(11f, 15f, 6f); shape(2f, 9f, 6f, 4f, 21f, 4f, 17f, 9f, filled = true) }
            "axis" -> { line(12f, 2f, 12f, 8f); line(12f, 11f, 12f, 13f); line(12f, 16f, 12f, 22f); ink.addOval(Rect(5f, 9.5f, 19f, 14.5f)); fill.addOval(Rect(5f, 9.5f, 19f, 14.5f)) }
            "crossaxis" -> { shape(3f, 8f, 12f, 5f, 12f, 19f, 3f, 22f, filled = true); shape(12f, 5f, 21f, 8f, 21f, 22f, 12f, 19f); accent.points(floatArrayOf(12f, 2.5f, 12f, 21f), false) }
            "normalaxis" -> { shape(3f, 20f, 8f, 13f, 21f, 13f, 16f, 20f, filled = true); accent.points(floatArrayOf(12f, 16.5f, 12f, 3f), false) }
            "mirror" -> { line(12f, 3f, 12f, 6f); line(12f, 9f, 12f, 12f); line(12f, 15f, 12f, 18f); line(12f, 20.5f, 12f, 21.5f); shape(9f, 6f, 9f, 18f, 3f, 18f); shape(15f, 6f, 15f, 18f, 21f, 18f, filled = true) }
            "dimension" -> { line(4f, 5f, 4f, 19f); line(20f, 5f, 20f, 19f); line(4f, 12f, 20f, 12f); solid.points(floatArrayOf(4f, 12f, 8f, 9.8f, 8f, 14.2f), true); solid.points(floatArrayOf(20f, 12f, 16f, 9.8f, 16f, 14.2f), true) }
            "centerline" -> { line(3f, 21f, 9f, 15f); line(11.3f, 12.7f, 12.7f, 11.3f); line(15f, 9f, 21f, 3f) }
            "construction" -> { line(4f, 20f, 7f, 17f); line(10f, 14f, 13f, 11f); line(16f, 8f, 20f, 4f) }
            "lookat" -> { shape(3f, 15f, 12f, 12f, 21f, 15f, 12f, 19f, filled = true); line(12f, 2f, 12f, 11f); line(9f, 8f, 12f, 11f, 15f, 8f) }
            // constraints
            "coincident" -> { line(4f, 20f, 11f, 13f); line(13f, 11f, 20f, 4f); circle(12f, 12f, 3f, solid) }
            "horizontal" -> { line(3f, 12f, 21f, 12f); ends(3f, 12f, 21f, 12f) }
            "vertical" -> { line(12f, 3f, 12f, 21f); ends(12f, 3f, 12f, 21f) }
            "parallel" -> { line(4f, 18f, 13f, 5f); line(11f, 19f, 20f, 6f) }
            "perpendicular" -> { line(4f, 19f, 20f, 19f); line(12f, 19f, 12f, 4f); accent.points(floatArrayOf(12f, 14f, 16f, 14f, 16f, 18f), false) }
            "equal" -> { line(5f, 9f, 19f, 9f); line(5f, 15f, 19f, 15f) }
            "tangent" -> { circle(12f, 14f, 6.5f); line(3f, 7.5f, 21f, 7.5f) }
            "midpoint" -> { line(3f, 18f, 21f, 18f); solid.points(floatArrayOf(12f, 17f, 8f, 10f, 16f, 10f), true) }
            "symmetric" -> { line(12f, 3f, 12f, 21f); line(9f, 8f, 4f, 12f, 9f, 16f); line(15f, 8f, 20f, 12f, 15f, 16f) }
            "collinear" -> { line(3f, 20f, 10f, 13f); line(14f, 9f, 21f, 2f); ends(10f, 13f, 14f, 9f) }
            "concentric" -> { circle(12f, 12f, 9f); circle(12f, 12f, 4f) }
            "fix" -> { shape(6f, 11f, 18f, 11f, 18f, 20f, 6f, 20f, filled = true); ink.moveTo(8f, 11f); ink.lineTo(8f, 8f); ink.arc(12f, 8f, 4f, 180f, 180f, false); ink.lineTo(16f, 11f) }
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
            "erase" -> { shape(9f, 5f, 21f, 5f, 21f, 19f, 9f, 19f, 3f, 12f); line(12f, 9f, 17f, 15f); line(17f, 9f, 12f, 15f) }
            "component" -> { shape(8f, 3f, 14f, 6f, 8f, 9f, 2f, 6f, filled = true); line(2f, 6f, 2f, 12f, 8f, 15f, 14f, 12f, 14f, 6f); line(8f, 9f, 8f, 15f); shape(16f, 13f, 21f, 15.5f, 16f, 18f, 11f, 15.5f, filled = true); line(11f, 15.5f, 11f, 19f, 16f, 21.5f, 21f, 19f, 21f, 15.5f); line(16f, 18f, 16f, 21.5f) }
            "newfolder" -> { shape(2f, 5f, 8f, 5f, 10f, 7f, 20f, 7f, 20f, 18f, 2f, 18f, filled = true); accent.points(floatArrayOf(17f, 12f, 17f, 22f), false); accent.points(floatArrayOf(12f, 17f, 22f, 17f), false) }
            "folder" -> shape(3f, 6f, 9f, 6f, 11f, 8f, 21f, 8f, 21f, 19f, 3f, 19f, filled = true)
            "sun" -> {
                circle(12f, 12f, 4f)
                for (a in 0 until 8) { val x = cos(a * PI / 4).toFloat(); val y = sin(a * PI / 4).toFloat(); line(12 + x * 7, 12 + y * 7, 12 + x * 9.5f, 12 + y * 9.5f) }
            }
            "moon" -> { ink.arc(12f, 12f, 8f, -63f, 216f, true); ink.quadraticTo(15f, 15f, 15.6f, 4.9f) }
            "down" -> line(7f, 10f, 12f, 15f, 17f, 10f)
            "up" -> line(7f, 14f, 12f, 9f, 17f, 14f)
            "right" -> line(10f, 7f, 15f, 12f, 10f, 17f)
        }
    }
}
