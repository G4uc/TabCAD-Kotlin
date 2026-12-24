package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Workspace

@Composable
fun CommandWindow(work: Workspace, modifier: Modifier) {
    when (work.command) {
        Command.Fillet -> FilletWindow(work, modifier)
        Command.Box -> BoxWindow(work, modifier)
        else -> Unit
    }
}

private fun millimetres(text: String, max: Double) = text.replace(',', '.').toDoubleOrNull()?.takeIf { it > 0 && it <= max }

/** Command window like Fusion's: selection, values, OK and Cancel. */
@Composable
private fun Window(work: Workspace, title: String, ready: Boolean, onOk: () -> Unit, modifier: Modifier, content: @Composable ColumnScope.() -> Unit) {
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    val cancel = { focus.clearFocus(); work.closeCommand() }
    BackHandler(onBack = cancel)
    Panel(modifier.width(262.dp)) {
        Box(Modifier.fillMaxWidth().height(32.dp).background(c.bar, Rounded), Alignment.CenterStart) { Label(title, Modifier.padding(start = 12.dp), 12, bold = true) }
        content()
        Row(Modifier.align(Alignment.End).padding(12.dp), Arrangement.spacedBy(8.dp)) {
            DialogButton(if (work.current?.busy == true) "Working…" else "OK", { focus.clearFocus(); onOk() }, primary = true, enabled = ready)
            DialogButton("Cancel", cancel)
        }
    }
}

@Composable
private fun LengthRow(name: String, text: String, onText: (String) -> Unit, max: Double, step: Double, wrong: Boolean = false, onDone: () -> Unit) {
    val c = LocalPalette.current
    val value = millimetres(text, max)
    fun change(d: Double) = onText(Format.number(((value ?: 0.0) + d).coerceIn(minOf(step, value ?: step), max)))
    Row(Modifier.padding(start = 12.dp, end = 4.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Label(name, Modifier.width(72.dp))
        IconButton("minus", "Smaller ${name.lowercase()}", { change(-step) })
        BasicTextField(
            text, { t -> onText(t.filter { it.isDigit() || it == '.' || it == ',' }.take(8)) },
            Modifier.weight(1f).height(34.dp).background(c.raised, Rounded).border(1.dp, if (value != null && !wrong) c.line else c.warning, Rounded).semantics { contentDescription = "$name in millimetres" },
            textStyle = TextStyle(color = if (wrong) c.warning else c.text, fontSize = 14.sp, textAlign = TextAlign.Center), singleLine = true, cursorBrush = SolidColor(c.accent),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal, imeAction = ImeAction.Done), keyboardActions = KeyboardActions { onDone() },
            decorationBox = { field -> Box(contentAlignment = Alignment.Center) { field() } })
        IconButton("plus", "Larger ${name.lowercase()}", { change(step) })
    }
}

@Composable
private fun FilletWindow(work: Workspace, modifier: Modifier) {
    val c = LocalPalette.current
    val picked = work.scene.selected
    val preview = work.preview
    var text by rememberSaveable { mutableStateOf("2") }
    val radius = millimetres(text, 1000.0)
    val ready = picked.isNotEmpty() && radius != null && !preview.failed && work.current?.canEdit == true
    val ok: () -> Unit = { if (ready) work.fillet(radius!!) }
    LaunchedEffect(picked, radius) { if (picked.isNotEmpty() && radius != null) work.previewFillet(radius) else work.endPreview() }
    Window(work, "FILLET", ready, ok, modifier) {
        Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Label("Edges", Modifier.width(80.dp))
            val any = picked.isNotEmpty()
            Box(Modifier.weight(1f).height(32.dp).background(if (any) c.hover else c.raised, Rounded).border(1.dp, if (any) c.line else c.accent, Rounded), Alignment.Center) {
                Label(if (any) work.scene.selection else "Select edges or faces")
            }
        }
        LengthRow("Radius", text, { text = it }, 1000.0, 0.5, preview.failed, ok)
        if (preview.failed) {
            val largest = preview.largest
            Label(if (preview.searching || largest != null) "Too large for the red edges." else "The red edges cannot be rounded.",
                Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 12, c.warning, lines = 2)
            if (largest != null) DialogButton("Use the largest: ${Format.number(largest)} mm", { text = Format.number(largest) }, Modifier.padding(start = 12.dp, end = 12.dp, top = 6.dp).fillMaxWidth())
        } else Label("Hold a finger on the screen to select more.", Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 11, c.dim, lines = 2)
    }
}

@Composable
private fun BoxWindow(work: Workspace, modifier: Modifier) {
    var length by rememberSaveable { mutableStateOf("60") }
    var width by rememberSaveable { mutableStateOf("40") }
    var height by rememberSaveable { mutableStateOf("20") }
    val max = 10000.0
    val size = listOf(length, width, height).map { millimetres(it, max) }
    val ready = size.none { it == null } && !work.preview.failed && work.current?.canEdit == true
    val ok: () -> Unit = { if (ready) work.box(size[0]!!, size[1]!!, size[2]!!) }
    LaunchedEffect(size) { if (size.none { it == null }) work.previewBox(size[0]!!, size[1]!!, size[2]!!) else work.endPreview() }
    Window(work, "BOX", ready, { ok() }, modifier) {
        LengthRow("Length", length, { length = it }, max, 5.0) { ok() }
        LengthRow("Width", width, { width = it }, max, 5.0) { ok() }
        LengthRow("Height", height, { height = it }, max, 5.0) { ok() }
    }
}

/** Where each command of the marking menu is, clockwise from the top. */
val MENU_PLACES = listOf(0f to -58f, 104f to -58f, 86f to 0f, 104f to 58f, 0f to 58f, -104f to 58f, -86f to 0f, -104f to -58f)

/** Marking menu: the pen button, a right click, or its own button when there is no pen. */
@Composable
fun MarkingMenu(work: Workspace, actions: Actions, width: Float, height: Float) {
    val scene = work.scene
    val at = scene.menuAt ?: return
    val c = LocalPalette.current
    val x = at.x.coerceIn(156f, maxOf(156f, width - 156))
    val y = at.y.coerceIn(90f, maxOf(90f, height - 90))
    fun close() { scene.menuAt = null }
    BackHandler { close() }
    Box(Modifier.fillMaxSize().pointerInput(Unit) { detectTapGestures { close() } }) {
        Spacer(Modifier.at((x - 14).dp, (y - 14).dp).size(28.dp).border(2.dp, c.accent, CircleShape))
        for ((command, place) in actions.settings.menu.zip(MENU_PLACES)) {
            if (command == Command.None) continue
            val enabled = command.enabled(work)
            Pressable({ close(); command.run(work, actions) }, Modifier.at((x + place.first - 48).dp, (y + place.second - 20).dp).size(96.dp, 40.dp), enabled, idle = c.panel, border = c.line) {
                Label(command.title, color = if (enabled) c.text else c.off)
            }
        }
    }
}
