package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.g4uc.tabcad.kt.ParameterInfo
import io.github.g4uc.tabcad.kt.Workspace
import kotlinx.coroutines.launch

/** Names for sizes. They can be used in every field and dimension, and in each other. */
@Composable
fun ParametersWindow(work: Workspace) {
    if (!work.parametersOpen) return
    val c = LocalPalette.current
    val shape = RoundedCornerShape(6.dp)
    val close = { work.parametersOpen = false }
    val scope = rememberCoroutineScope()
    var error by remember { mutableStateOf<String?>(null) }
    var added by remember { mutableIntStateOf(0) } // empties the last row after every added one
    val list = work.current?.parameters.orEmpty()
    fun run(action: suspend () -> String?, done: () -> Unit = {}) { scope.launch { error = action(); if (error == null) done() } }
    // The window moves when the keyboard opens or closes, so a tap beside it must not close it.
    Dialog(close, DialogProperties(dismissOnClickOutside = false)) {
        Column(Modifier.widthIn(max = 560.dp).background(c.panel, shape).border(1.dp, c.line, shape)) {
            Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 18.dp, end = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Label("Parameters", Modifier.weight(1f), 17, bold = true)
                IconButton("close", "Close parameters", close)
            }
            MenuLine()
            Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()).padding(horizontal = 14.dp), Arrangement.spacedBy(6.dp)) {
                Row(Modifier.padding(top = 4.dp)) {
                    Label("Name", Modifier.width(140.dp).padding(start = 4.dp), 12, c.dim)
                    Label("Expression", Modifier.weight(1f).padding(start = 8.dp), 12, c.dim)
                    Label("Value", Modifier.width(120.dp), 12, c.dim)
                }
                list.forEachIndexed { i, p ->
                    key(i, p.name, p.text) { ParameterRow(p, { name, text -> run({ work.setParameter(i, name, text) }) }) { run({ work.removeParameter(i) }) } }
                }
                key("new") { ParameterRow(null, { name, text -> run({ work.setParameter(list.size, name, text) }) { ++added } }, added, null) }
            }
            error?.let { Label(it, Modifier.padding(start = 18.dp, end = 18.dp, top = 8.dp), 13, c.warning, lines = 3) }
            Label("Lengths are in mm. For example: width / 2 + 3 mm, max(a, b), 1 in.", Modifier.padding(18.dp, 12.dp), 12, c.dim, lines = 2)
        }
    }
}

@Composable
private fun ParameterRow(now: ParameterInfo?, onChange: (String, String) -> Unit, added: Int = 0, onDelete: (() -> Unit)?) {
    val c = LocalPalette.current
    var name by remember { mutableStateOf(now?.name.orEmpty()) }
    var text by remember { mutableStateOf(now?.text.orEmpty()) }
    val first = remember { FocusRequester() }
    // The same row stays for the next parameter: the keyboard remains open and the window does not jump.
    LaunchedEffect(added) { if (added > 0) { name = ""; text = ""; first.requestFocus() } }
    fun commit() { if (name.isNotBlank() && text.isNotBlank() && (name != now?.name || text != now.text)) onChange(name, text) }
    Row(verticalAlignment = Alignment.CenterVertically) {
        TextBox(name, { name = it }, if (now == null) "New parameter name" else "Name of ${now.name}", Modifier.width(140.dp).focusRequester(first), "name", { if (now != null) commit() }, ::commit)
        TextBox(text, { text = it }, if (now == null) "New parameter expression" else "Expression of ${now.name}", Modifier.weight(1f).padding(start = 8.dp), "20 mm", { if (now != null) commit() }, ::commit)
        Row(Modifier.width(120.dp).padding(start = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            if (now == null) DialogButton("Add", ::commit, primary = true, enabled = name.isNotBlank() && text.isNotBlank())
            else {
                Label(if (now.wrong) "Error" else now.value, Modifier.weight(1f), color = if (now.wrong) c.warning else c.text)
                IconButton("delete", "Delete ${now.name}", { onDelete?.invoke() }, size = 36.dp)
            }
        }
    }
}

@Composable
internal fun TextBox(text: String, onText: (String) -> Unit, about: String, modifier: Modifier, empty: String, onLeave: () -> Unit, onDone: () -> Unit, letters: Boolean = false) {
    val c = LocalPalette.current
    var has by remember { mutableStateOf(false) }
    BasicTextField(
        text, { onText(it.take(200)) },
        modifier.height(36.dp).background(c.raised, Rounded).border(1.dp, if (has) c.accent else c.line, Rounded).onFocusChanged { if (has && !it.isFocused) onLeave(); has = it.isFocused }.semantics { contentDescription = about },
        textStyle = TextStyle(color = c.text, fontSize = 14.sp), singleLine = true, cursorBrush = SolidColor(c.accent),
        keyboardOptions = KeyboardOptions(autoCorrectEnabled = false, keyboardType = if (letters) KeyboardType.Text else KeyboardType.Ascii, imeAction = ImeAction.Done), keyboardActions = KeyboardActions { onDone() },
        decorationBox = { inner ->
            Box(Modifier.fillMaxWidth().padding(horizontal = 8.dp), Alignment.CenterStart) {
                if (text.isEmpty()) Label(empty, color = c.off)
                inner()
            }
        })
}
