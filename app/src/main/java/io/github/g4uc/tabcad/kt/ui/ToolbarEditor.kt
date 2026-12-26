package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.awaitTouchSlopOrCancellation
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.hoverable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsHoveredAsState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInParent
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.zIndex
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.ToolGroup
import io.github.g4uc.tabcad.kt.ToolTab
import io.github.g4uc.tabcad.kt.Tools

private const val CELL = 46f // dp
private const val TITLE = 24f
private const val BETWEEN = 16f // the words above the menu
private const val GAP = 12f

/** The blocks of a section that are in the toolbar, or those in its menu; [top] in dp */
private class Zone(val section: ToolGroup, val shown: Boolean, val tools: List<Command>, val top: Float, columns: Int) {
    val height = maxOf(1, (tools.size + columns - 1) / columns) * CELL
}
private fun zones(tools: Map<ToolGroup, Tools>, tab: ToolTab, columns: Int): List<Zone> {
    var y = 0f
    return ToolGroup.entries.filter { it.tab == tab }.flatMap { section ->
        val t = tools[section] ?: section.first
        val bar = Zone(section, true, t.shown, y + TITLE, columns)
        val menu = Zone(section, false, t.more, bar.top + bar.height + BETWEEN, columns)
        y = menu.top + menu.height + GAP
        listOf(bar, menu)
    }
}

/** Every tool is a block with its icon, which is dragged to where it should be: in the toolbar, or in the menu below it. */
@Composable
fun ToolbarEditor(tools: Map<ToolGroup, Tools>, tab: ToolTab, scroll: ScrollState, onChange: (Map<ToolGroup, Tools>) -> Unit) {
    val c = LocalPalette.current
    var named by remember { mutableStateOf<Command?>(null) }
    var held by remember { mutableStateOf<Command?>(null) }
    var at by remember { mutableStateOf(Offset.Zero) } // of the pointer, in dp
    var top by remember { mutableFloatStateOf(0f) } // of the blocks in what is scrolled, in pixels
    Label(named?.let { "${it.title}: " + if (tools.any { (s, t) -> s.tab == tab && it in t.shown }) "in the toolbar" else "in the menu" } ?: "Drag the tools to where you want them. Tap one to see its name.",
        Modifier.padding(vertical = 6.dp), 13, if (named == null) c.dim else c.text, bold = named != null, lines = 2)
    BoxWithConstraints(Modifier.fillMaxWidth().onGloballyPositioned { top = it.positionInParent().y }) {
        val columns = (maxWidth.value / CELL).toInt().coerceAtLeast(1)
        val all = zones(tools, tab, columns)
        val density = LocalDensity.current.density
        val now by rememberUpdatedState(all)
        val drop by rememberUpdatedState({ command: Command ->
            val zone = all.minBy { if (at.y < it.top) it.top - at.y else (at.y - it.top - it.height).coerceAtLeast(0f) }
            val place = ((at.y - zone.top) / CELL).toInt().coerceAtLeast(0) * columns + (at.x / CELL).toInt().coerceIn(0, columns - 1)
            val to = Tools.moved(tools, command, zone.section, zone.shown, place)
            if (to != tools) onChange(to)
        })
        // Near the edge of the window what is behind it comes nearer
        LaunchedEffect(held) {
            val command = held ?: return@LaunchedEffect
            while (true) {
                withFrameNanos {}
                val y = top + at.y * density - scroll.value
                val by = if (y < 40 * density) -7 * density else if (y > scroll.viewportSize - 40 * density) 7 * density else continue
                val moved = scroll.dispatchRawDelta(by)
                if (moved != 0f) { at = at.copy(y = at.y + moved / density); drop(command) }
            }
        }
        Box(Modifier.fillMaxWidth().height((all.last().top + all.last().height).dp).pointerInput(columns) {
            fun dp(p: Offset) = Offset(p.x / this.density, p.y / this.density)
            awaitEachGesture {
                val down = awaitFirstDown()
                val p = dp(down.position)
                val command = now.firstOrNull { p.y >= it.top && p.y < it.top + it.height }?.let { it.tools.getOrNull(((p.y - it.top) / CELL).toInt() * columns + (p.x / CELL).toInt().also { x -> if (x >= columns) return@awaitEachGesture }) } ?: return@awaitEachGesture
                val start = awaitTouchSlopOrCancellation(down.id) { change, _ -> change.consume() }
                named = command
                if (start == null) return@awaitEachGesture
                at = dp(start.position)
                held = command
                try { drag(start.id) { it.consume(); at = dp(it.position); drop(command) } } finally { held = null }
            }
        }) {
            for (zone in all) {
                val name = if (zone.shown) zone.section.title else "In the menu"
                Label(name, Modifier.offset(2.dp, (zone.top - if (zone.shown) TITLE - 4 else BETWEEN - 1).dp), if (zone.shown) 12 else 11, if (zone.shown) c.text else c.dim, bold = zone.shown)
                Box(Modifier.offset(0.dp, zone.top.dp).size((columns * CELL).dp, zone.height.dp).background(if (zone.shown) c.raised else c.bar, Rounded).border(1.dp, c.line, Rounded), Alignment.Center) {
                    if (zone.tools.isEmpty()) Label(if (zone.shown) "Nothing in the toolbar" else "Nothing in the menu", size = 12, color = c.dim)
                }
                zone.tools.forEachIndexed { i, command ->
                    key(command) { if (command != held) Block(command, zone.shown, command == named, Modifier.offset((i % columns * CELL).dp, (zone.top + i / columns * CELL).dp)) }
                }
            }
            held?.let { Block(it, true, true, Modifier.zIndex(1f).offset((at.x - CELL / 2).dp, (at.y - CELL / 2).dp).shadow(6.dp, Rounded)) }
        }
    }
}

@Composable
private fun Block(command: Command, shown: Boolean, lit: Boolean, modifier: Modifier) {
    val c = LocalPalette.current
    val source = remember { MutableInteractionSource() }
    val hovered by source.collectIsHoveredAsState()
    Box(modifier.size(CELL.dp).padding(3.dp).background(if (lit) c.hover else c.panel, Rounded).border(1.dp, if (lit) c.accent else c.line, Rounded).hoverable(source)
        .semantics { contentDescription = "${command.title} in the ${if (shown) "toolbar" else "menu"}" }, Alignment.Center) {
        Glyph(command.glyph, if (shown) c.text else c.dim, if (shown) c.accent else c.dim, 26.dp)
        Hint(command.title, hovered)
    }
}
