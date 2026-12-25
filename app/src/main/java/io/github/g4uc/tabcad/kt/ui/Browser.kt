package io.github.g4uc.tabcad.kt.ui

import android.os.SystemClock
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.BrowserItem
import io.github.g4uc.tabcad.kt.Paint
import io.github.g4uc.tabcad.kt.Workspace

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
        Column(Modifier.heightIn(max = 306.dp).verticalScroll(rememberScrollState())) {
            var hiddenBelow = Int.MAX_VALUE
            items.forEachIndexed { i, item ->
                if (item.depth > hiddenBelow) return@forEachIndexed
                hiddenBelow = Int.MAX_VALUE
                val full = items.getOrNull(i + 1)?.let { it.depth > item.depth } == true
                val shut = full && item.id in closed
                if (shut) hiddenBelow = item.depth
                ItemEntry(work, item, items, full, shut, free, { closed = if (shut) closed - item.id else closed + item.id }) { renaming = item }
            }
        }
    }
    renaming?.let { item -> Rename(item, { renaming = null }) { renaming = null; work.arrange("name ${item.id} $it", "Renamed") } }
}

@Composable
private fun ItemEntry(work: Workspace, item: BrowserItem, all: List<BrowserItem>, full: Boolean, shut: Boolean, free: Boolean, onFold: () -> Unit, onRename: () -> Unit) {
    val c = LocalPalette.current
    var open by remember { mutableStateOf(false) }
    var moving by remember { mutableStateOf(false) }
    var tapped by remember { mutableLongStateOf(0) }
    Box {
        Row(Modifier.fillMaxWidth().height(34.dp), verticalAlignment = Alignment.CenterVertically) {
            Spacer(Modifier.width((2 + item.depth * 16).dp))
            if (full) Pressable(onFold, Modifier.width(24.dp).height(34.dp), hint = "Fold ${item.name}") { Glyph(if (shut) "right" else "down", c.dim, c.dim, 18.dp) } else Spacer(Modifier.width(24.dp))
            IconButton(if (item.visible) "eye" else "eyeoff", "Show or hide ${item.name}", { work.showItem(item) }, enabled = free, size = 32.dp)
            Pressable({ // the first tap selects at once, a second one soon after it opens the menu
                val now = SystemClock.uptimeMillis()
                if (now - tapped < 400) { tapped = 0; moving = false; open = free } else { tapped = now; work.browse(item) }
            }, Modifier.weight(1f).height(34.dp), lit = item.id in work.browsed, hint = item.name) {
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Glyph(when (item.kind) { "body" -> "block"; else -> item.kind }, c.dim, c.accent, 17.dp)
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
            if (item.kind == "plane" || item.kind == "axis") MenuItem("Edit…", work.studio == null) { open = false; work.editStep(item.step) }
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
