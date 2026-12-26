package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.FileWindow
import io.github.g4uc.tabcad.kt.Kind
import io.github.g4uc.tabcad.kt.StepInfo
import io.github.g4uc.tabcad.kt.Workspace

/** Every step of the part. The one with the coloured frame is the marker: what comes after it is not built. */
@Composable
fun Timeline(work: Workspace) {
    val c = LocalPalette.current
    val part = work.current
    val now = part?.step ?: 0
    val last = (part?.steps?.size ?: 1) - 1
    val free = part?.canEdit == true && work.sketch == null && work.sheet == null && work.studio == null && work.picture == null
    Column(Modifier.fillMaxWidth().height(BOTTOM_HEIGHT.dp).background(c.panel)) {
        Spacer(Modifier.fillMaxWidth().height(1.dp).background(c.line))
        Row(Modifier.fillMaxSize().padding(horizontal = 8.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
            Row {
                IconButton("first", "Go to the start", { work.goTo(0) }, enabled = free && now > 0, size = 34.dp)
                IconButton("back", "One step back", { work.goTo(now - 1) }, enabled = free && now > 0, size = 34.dp)
                IconButton("next", "One step forward", { work.goTo(now + 1) }, enabled = free && now < last, size = 34.dp)
                IconButton("last", "Go to the end", { work.goTo(last) }, enabled = free && now < last, size = 34.dp)
            }
            val steps = rememberLazyListState()
            val hidden = if (part?.steps?.firstOrNull()?.kind == "new") 1 else 0 // an empty file is no step of its own
            LaunchedEffect(now) { steps.animateScrollToItem(maxOf(0, now - hidden)) }
            LazyRow(Modifier.weight(1f), steps, horizontalArrangement = Arrangement.spacedBy(3.dp)) {
                itemsIndexed(part?.steps.orEmpty().drop(hidden)) { k, step -> (k + hidden).let { i -> StepButton(work, i, step, i == now, i > now, free) } }
            }
            Label(part?.message ?: "", Modifier.widthIn(max = 330.dp), 12, c.dim)
            Spacer(Modifier.size(1.dp, 24.dp).background(c.line))
            Label(work.scene.selection, size = 12)
            if (work.scene.penInfo.isNotEmpty()) Label(work.scene.penInfo, size = 12, color = c.dim)
        }
    }
}

@Composable
private fun StepButton(work: Workspace, i: Int, step: StepInfo, marker: Boolean, later: Boolean, free: Boolean) {
    val c = LocalPalette.current
    var open by remember { mutableStateOf(false) }
    val wrong = step.error.isNotEmpty()
    val kind = Kind.of(step.kind)
    val edited = work.form?.step == i || work.sketch?.step == i
    Box {
        Pressable({ open = true }, Modifier.size(40.dp, 38.dp).alpha(if (later || step.suppressed) 0.45f else 1f), free, marker || edited, step.label + if (wrong) ", has a problem" else "", c.raised, if (wrong) c.warning else if (marker || edited) c.accent else c.line) {
            Glyph(kind?.glyph ?: "block", c.text, if (wrong) c.warning else c.accent, 22.dp)
            if (step.suppressed) Glyph("close", c.warning, c.warning, 34.dp)
            if (wrong) Glyph("warning", c.warning, c.warning, 15.dp, Modifier.align(Alignment.TopEnd))
        }
        MenuPopup(open, { open = false }) {
            fun item(action: () -> Unit) = { open = false; action() }
            Label(step.label, Modifier.padding(14.dp, 8.dp), 13, bold = true)
            if (wrong) Label(step.error, Modifier.padding(start = 14.dp, end = 14.dp, bottom = 8.dp), 12, c.warning, lines = 4)
            MenuLine()
            if (step.isSketch) {
                MenuItem("Edit Sketch", !step.suppressed && !wrong, item { work.editSketch(i) })
                MenuItem("Change Plane…", onClick = item { work.editStep(i) })
                MenuItem(if (step.visible) "Hide Sketch" else "Show Sketch", !step.suppressed && !later, item { work.showSketch(i, !step.visible) })
            } else if (kind == Kind.Svg) {
                MenuItem("Edit SVG…", !step.suppressed, item { work.editStep(i) })
                MenuItem("Turn into Sketch", !step.suppressed && !wrong, item { work.loosen(i) })
                MenuItem(if (step.visible) "Hide SVG" else "Show SVG", !step.suppressed && !later, item { work.showSketch(i, !step.visible) })
            } else if (step.isConstruction) {
                MenuItem("Edit ${kind?.title}…", onClick = item { work.editStep(i) })
                MenuItem(if (step.visible) "Hide" else "Show", !step.suppressed && !wrong && !later, item { work.showSketch(i, !step.visible) })
            } else if (kind != null) MenuItem("Edit ${kind.title}…", onClick = item { work.editStep(i) })
            if (kind == Kind.Insert) MenuItem("Replace Part…", onClick = item { work.files = FileWindow(null, inserts = true, step = i) })
            if (!marker) MenuItem("Move Marker Here", onClick = item { work.goTo(i) })
            if (i > 0) {
                MenuItem(if (step.suppressed) "Unsuppress" else "Suppress", onClick = item { work.suppress(i, !step.suppressed) })
                MenuItem("Delete", onClick = item { work.delete(i) })
            }
        }
    }
}
