package io.github.g4uc.tabcad.kt.ui

import android.os.SystemClock
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.AwaitPointerEventScope
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.BrowserItem
import io.github.g4uc.tabcad.kt.Paint
import io.github.g4uc.tabcad.kt.Workspace
import kotlin.math.floor

/** The bodies, sketches, folders and components of the part as a tree. */
@Composable
fun Browser(work: Workspace, modifier: Modifier) {
    val c = LocalPalette.current
    val scene = work.scene
    val part = work.current
    var expanded by rememberSaveable { mutableStateOf(true) }
    var adding by remember { mutableStateOf(false) }
    var closed by remember(part) { mutableStateOf(emptySet<String>()) }
    var renaming by remember(part) { mutableStateOf<BrowserItem?>(null) }
    val free = part?.canEdit == true && work.sketch == null
    val density = LocalDensity.current
    Panel(modifier.width(236.dp)) {
        Row(Modifier.fillMaxWidth().height(36.dp), verticalAlignment = Alignment.CenterVertically) {
            Pressable({ expanded = !expanded }, Modifier.weight(1f).height(36.dp), hint = null) {
                Row(Modifier.fillMaxWidth().padding(start = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                    Glyph(if (expanded) "down" else "right", c.dim, c.dim, 18.dp)
                    Label("BROWSER", Modifier.padding(start = 4.dp), 11, c.dim, bold = true)
                }
            }
            Box {
                IconButton("newfolder", "New folder or component", { adding = true }, enabled = free, size = 36.dp)
                MenuPopup(adding, { adding = false }) {
                    MenuItem("New Component") { adding = false; expanded = true; work.arrange("new component", "Component added") }
                    MenuItem("New Folder") { adding = false; expanded = true; work.arrange("new folder", "Folder added") }
                }
            }
        }
        if (!expanded) return@Panel
        Spacer(Modifier.fillMaxWidth().height(1.dp).background(c.line))
        Entry(0, "file", part?.name ?: "")
        Entry(1, "grid", "Grid", scene.gridVisible, scene::toggleGrid)
        if (part?.isMesh == true) Entry(1, "block", "Mesh1", scene.bodyVisible, scene::toggleBody)
        val items = part?.browser.orEmpty()
        val shown = ArrayList<BrowserItem>()
        val full = HashSet<String>()
        var hiddenBelow = Int.MAX_VALUE
        items.forEachIndexed { i, item ->
            if (item.depth > hiddenBelow) return@forEachIndexed
            hiddenBelow = Int.MAX_VALUE
            if (items.getOrNull(i + 1)?.let { it.depth > item.depth } == true) full += item.id
            if (item.id in full && item.id in closed) hiddenBelow = item.depth
            shown += item
        }
        val scroll = rememberScrollState()
        var held by remember(part) { mutableStateOf<Held?>(null) }
        val now by rememberUpdatedState(if (free) shown else emptyList())
        val target = held?.let { goal(it, shown, scroll.value, density) }
        val move by rememberUpdatedState({ to: Held? -> held = to })
        val drop by rememberUpdatedState({ h: Held ->
            val to = goal(h, now, scroll.value, density)
            held = null
            if (items.none { it.kind == "folder" || it.kind == "component" }) part?.say("Make a folder first, with the button above")
            else if (to != null) work.arrange("in ${h.item.id} ${to.ifEmpty { "-" }}", "${h.item.name} moved to ${items.firstOrNull { it.id == to }?.name ?: "the top"}")
        })
        Box(Modifier.draggedBodies(scroll, { now }, { move(it) }, { drop(it) })) {
            Column(Modifier.heightIn(max = 306.dp).verticalScroll(scroll).border(1.dp, if (target == "") c.accent else Color.Transparent, Rounded)) {
                for (item in shown) {
                    val shut = item.id in full && item.id in closed
                    ItemEntry(work, item, items, item.id in full, shut, free, target == item.id, { closed = if (shut) closed - item.id else closed + item.id }) { renaming = item }
                }
            }
            held?.let { h ->
                Row(Modifier.offset { IntOffset((h.at.x - 20.dp.toPx()).toInt().coerceAtLeast(0), (h.at.y - ROW.toPx() / 2).toInt()) }.shadow(4.dp, Rounded).background(c.raised, Rounded).border(1.dp, c.accent, Rounded).height(ROW).padding(horizontal = 8.dp),
                    verticalAlignment = Alignment.CenterVertically) {
                    Glyph("block", c.dim, c.accent, 17.dp)
                    Label(h.item.name, Modifier.widthIn(max = 140.dp).padding(start = 6.dp))
                }
                LaunchedEffect(h.item) { // near an edge the list goes on
                    val step = 5 * density.density
                    while (true) withFrameNanos {
                        val y = (held?.at?.y ?: 100f * density.density) / density.density
                        scroll.dispatchRawDelta(if (y < 20) -step else if (y > 286) step else 0f)
                    }
                }
            }
        }
    }
    renaming?.let { item -> Rename(item, { renaming = null }) { renaming = null; work.arrange("name ${item.id} $it", "Renamed") } }
}

private val ROW = 34.dp
/** A body on its way to another folder; [at] is where the finger is in the list. */
private class Held(val item: BrowserItem, val at: Offset)

/** The folder or component under the body that is held, "" for the top, null when it is there already. */
private fun goal(held: Held, shown: List<BrowserItem>, scrolled: Int, density: Density): String? {
    fun home(i: Int): String { // what is around an entry
        var depth = shown[i].depth
        for (k in i - 1 downTo 0) if (shown[k].depth < depth) { depth = shown[k].depth; if (shown[k].kind == "folder" || shown[k].kind == "component") return shown[k].id }
        return ""
    }
    val at = floor((held.at.y + scrolled) / with(density) { ROW.toPx() }).toInt()
    val over = shown.getOrNull(at)
    val to = if (over == null) "" else if (over.kind == "folder" || over.kind == "component") over.id else home(at)
    val from = shown.indexOfFirst { it.id == held.item.id }
    return to.takeIf { from >= 0 && it != home(from) }
}

/** Bodies follow the pen at once. A finger lifts one by resting on it, or also at once when there is nothing to scroll. */
private fun Modifier.draggedBodies(scroll: ScrollState, shown: () -> List<BrowserItem>, onMove: (Held?) -> Unit, onDrop: (Held) -> Unit): Modifier = pointerInput(scroll) {
    awaitEachGesture {
        val down = awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
        val item = shown().getOrNull(((down.position.y + scroll.value) / ROW.toPx()).toInt())
        if (item?.kind != "body" || down.position.x < (58 + item.depth * 16).dp.toPx()) return@awaitEachGesture // left of it are the arrow and the eye
        val free = down.type != PointerType.Touch || scroll.maxValue == 0
        suspend fun AwaitPointerEventScope.next() = awaitPointerEvent(PointerEventPass.Initial).changes.firstOrNull { it.id == down.id }?.takeIf { it.pressed }
        val lifted = withTimeoutOrNull(viewConfiguration.longPressTimeoutMillis) {
            var pulled: Boolean? = null
            while (pulled == null) {
                val c = next()
                if (c == null) pulled = false else if ((c.position - down.position).getDistance() > viewConfiguration.touchSlop) pulled = free
            }
            pulled
        } ?: true
        if (!lifted) return@awaitEachGesture
        var held = Held(item, down.position)
        var moved = false
        onMove(held)
        while (true) {
            val e = awaitPointerEvent(PointerEventPass.Initial)
            val c = e.changes.firstOrNull { it.id == down.id } ?: break
            e.changes.forEach { it.consume() } // neither a tap nor scrolling
            if (!c.pressed) break
            moved = moved || (c.position - down.position).getDistance() > viewConfiguration.touchSlop
            held = Held(item, c.position)
            onMove(held)
        }
        if (moved) onDrop(held) else onMove(null)
    }
}

@Composable
private fun ItemEntry(work: Workspace, item: BrowserItem, all: List<BrowserItem>, full: Boolean, shut: Boolean, free: Boolean, aimed: Boolean, onFold: () -> Unit, onRename: () -> Unit) {
    val c = LocalPalette.current
    var open by remember { mutableStateOf(false) }
    var moving by remember { mutableStateOf(false) }
    var tapped by remember { mutableLongStateOf(0) }
    Box(Modifier.background(if (aimed) c.hover else Color.Transparent, Rounded).border(1.dp, if (aimed) c.accent else Color.Transparent, Rounded)) {
        Row(Modifier.fillMaxWidth().height(ROW), verticalAlignment = Alignment.CenterVertically) {
            Spacer(Modifier.width((2 + item.depth * 16).dp))
            if (full) Pressable(onFold, Modifier.width(24.dp).height(34.dp), hint = "Fold ${item.name}") { Glyph(if (shut) "right" else "down", c.dim, c.dim, 18.dp) } else Spacer(Modifier.width(24.dp))
            IconButton(if (item.visible) "eye" else "eyeoff", "Show or hide ${item.name}", { work.showItem(item) }, enabled = free, size = 32.dp)
            Pressable({ // the first tap selects at once, a second one soon after it opens the menu
                val now = SystemClock.uptimeMillis()
                if (now - tapped < 400) { tapped = 0; moving = false; open = free } else { tapped = now; work.browse(item) }
            }, Modifier.weight(1f).height(34.dp), lit = item.id in work.browsed, hint = item.name) {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Glyph(when (item.kind) { "body" -> "block"; "svg" -> "importsvg"; "canvas" -> "picture"; else -> item.kind }, c.dim, c.accent, 17.dp)
                    Label(item.name, Modifier.weight(1f).padding(start = 6.dp, end = 6.dp), color = if (item.visible) c.text else c.dim)
                    Paint.read(item.paint)?.let { Spacer(Modifier.padding(end = 10.dp).size(11.dp).background(Color(0xFF000000.toInt() or it.shown), CircleShape).border(1.dp, c.line, CircleShape)) }
                }
            }
        }
        MenuPopup(open, { open = false }) {
            fun act(command: String, done: String) { open = false; work.arrange(command, done) }
            if (moving) {
                MenuItem("Top of the browser") { act("in ${item.id} -", "Moved") }
                for (g in all) if (g.id != item.id && (g.kind == "component" || g.kind == "folder" && item.kind != "folder")) MenuItem(g.name) { act("in ${item.id} ${g.id}", "Moved to ${g.name}") }
                return@MenuPopup
            }
            MenuItem("Rename…") { open = false; onRename() }
            if (item.kind != "component") MenuItem("Move to…", all.any { it.id != item.id && (it.kind == "component" || it.kind == "folder" && item.kind != "folder") }) { moving = true }
            if (item.kind == "plane" || item.kind == "axis" || item.kind == "canvas") MenuItem("Edit…", work.studio == null) { open = false; work.editStep(item.step) }
            if (item.kind == "svg") {
                MenuItem("Edit SVG…", work.studio == null) { open = false; work.editStep(item.step) }
                MenuItem("Turn into Sketch", work.studio == null) { open = false; work.loosen(item.step) }
            }
            if (item.kind == "sketch") MenuItem("Edit Sketch", work.studio == null) { open = false; work.editSketch(item.step) }
            if (item.kind == "folder" || item.kind == "component") MenuItem("Remove, Keep What Is Inside") { act("delete ${item.id}", "${item.name} removed") }
        }
    }
}

@Composable
private fun Rename(item: BrowserItem, onClose: () -> Unit, onName: (String) -> Unit) {
    var name by remember { mutableStateOf(item.name) }
    val first = remember { FocusRequester() }
    fun done() { if (name.isNotBlank()) onName(name.trim()) }
    MessageBox("Rename ${item.name}", onClose) {
        Column {
            TextBox(name, { name = it.take(60) }, "New name", Modifier.fillMaxWidth().focusRequester(first), "Name", {}, ::done, letters = true)
            Row(Modifier.padding(top = 14.dp), Arrangement.spacedBy(8.dp)) {
                DialogButton("OK", ::done, primary = true, enabled = name.isNotBlank())
                DialogButton("Cancel", onClose)
            }
        }
        LaunchedEffect(Unit) { first.requestFocus() }
    }
}

@Composable
private fun Entry(depth: Int, glyph: String, name: String, visible: Boolean = true, onToggle: (() -> Unit)? = null) {
    val c = LocalPalette.current
    Row(Modifier.fillMaxWidth().height(34.dp), verticalAlignment = Alignment.CenterVertically) {
        Spacer(Modifier.width(if (depth == 0) 10.dp else 26.dp))
        if (onToggle != null) IconButton(if (visible) "eye" else "eyeoff", "Show or hide $name", onToggle, size = 32.dp)
        Glyph(glyph, c.dim, c.accent, 17.dp)
        Label(name, Modifier.padding(start = 6.dp, end = 6.dp), bold = depth == 0)
    }
}
