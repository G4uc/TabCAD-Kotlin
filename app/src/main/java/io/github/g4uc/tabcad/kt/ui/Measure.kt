package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Native
import io.github.g4uc.tabcad.kt.Workspace
import kotlin.math.hypot

/** Results of Measure, in the place where commands have their window. */
@Composable
fun MeasureWindow(work: Workspace, modifier: Modifier) {
    val c = LocalPalette.current
    BackHandler(onBack = work::closeMeasure)
    Panel(modifier.width(286.dp)) {
        Heading("MEASURE")
        val rows = work.measured?.rows.orEmpty()
        Column(Modifier.heightIn(max = 330.dp).verticalScroll(rememberScrollState())) {
            for ((label, value) in rows) {
                if (value.isEmpty()) Label(label, Modifier.padding(start = 12.dp, end = 12.dp, top = 10.dp), 12, c.accent, bold = true)
                else Row(Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, top = 5.dp), Arrangement.SpaceBetween) {
                    Label(label, color = c.dim)
                    Label(value, bold = label == "Distance")
                }
            }
        }
        val hint = when {
            rows.isEmpty() -> "Tap a face, an edge, a corner or a part of a sketch."
            work.scene.selected.size == 1 -> "Tap a second item for the distance and the angle between them."
            else -> "The next tap starts again. Hold a finger on the screen to add up more items."
        }
        Label(hint, Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 11, c.dim, lines = 3)
        Row(Modifier.align(Alignment.End).padding(12.dp), Arrangement.spacedBy(8.dp)) {
            DialogButton("Clear", work.scene::clearSelection, enabled = rows.isNotEmpty())
            DialogButton("Close", work::closeMeasure, primary = true)
        }
    }
}

/** The measured distances over the part. */
@Composable
fun MeasuredLines(work: Workspace) {
    val found = work.measured ?: return
    if (!work.measuring || work.scene.frame < 0 || found.lines.isEmpty()) return
    val c = LocalPalette.current
    val values = found.rows.filter { it.first == "Distance" || it.first.startsWith("Between ") && it.second.isNotEmpty() || it.first.startsWith("From ") }.map { it.second }
    // With no gap between the items the first line is already one of the others.
    val shown = found.lines.zip(values.takeLast(found.lines.size)).map { (line, value) ->
        val see = FloatArray(5)
        fun at(i: Int): Offset { Native.viewSee(work.scene.handle, doubleArrayOf(line[i], line[i + 1], line[i + 2], 0.0, 0.0, 1.0), see); return Offset(see[0], see[1]) }
        Triple(at(0), at(3), value)
    }
    Box(Modifier.fillMaxSize().clipToBounds()) {
        Canvas(Modifier.fillMaxSize()) {
            for ((i, s) in shown.withIndex()) {
                val a = Offset(s.first.x.dp.toPx(), s.first.y.dp.toPx())
                val b = Offset(s.second.x.dp.toPx(), s.second.y.dp.toPx())
                drawLine(c.warning, a, b, 2.dp.toPx(), StrokeCap.Round, if (i == 0) null else PathEffect.dashPathEffect(floatArrayOf(6.dp.toPx(), 5.dp.toPx())))
                drawCircle(c.warning, 4.dp.toPx(), a)
                drawCircle(c.warning, 4.dp.toPx(), b)
            }
        }
        for ((i, s) in shown.withIndex()) {
            val (a, b, value) = s
            val long = hypot(b.x - a.x, b.y - a.y)
            val side = if (long > 1) Offset(-(b.y - a.y) / long, (b.x - a.x) / long) else Offset(0f, -1f)
            val at = (a + b) / 2f + side * (if (i == 0) 20f else -20f)
            Box(Modifier.at((at.x - 34).dp, (at.y - 13).dp).background(c.panel, Rounded).border(1.dp, c.line, Rounded)) { Label(value, Modifier.padding(8.dp, 4.dp), 13, bold = true) }
        }
    }
}
