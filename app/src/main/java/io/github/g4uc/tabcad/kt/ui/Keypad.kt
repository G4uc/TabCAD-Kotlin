package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.key.utf16CodePoint
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntRect
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Popup
import androidx.compose.ui.window.PopupPositionProvider
import androidx.compose.ui.window.PopupProperties

/**
 * A field for a plain number. It has its own small keypad beside it, so the keyboard of Android stays closed and
 * nothing is covered. [onLetters] asks for the real keyboard, because an expression is wanted.
 */
@Composable
internal fun NumberField(text: String, onText: (String) -> Unit, name: String, modifier: Modifier, unit: String, wrong: Boolean, focused: Boolean, onLetters: () -> Unit, onEnter: () -> Unit, onDone: () -> Unit) {
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    val request = remember { FocusRequester() }
    var has by remember { mutableStateOf(false) }
    var all by remember { mutableStateOf(true) } // the next digit replaces the whole number
    val latest = remember { arrayOf(text) } // two quick digits can come before the next drawing brings the new text
    latest[0] = text
    fun say(new: String) { latest[0] = new; onText(new) }
    if (focused) LaunchedEffect(Unit) { request.requestFocus() }
    fun put(sign: Char) {
        val before = if (all) "" else latest[0]
        if (sign == '.' && '.' in before) return
        all = false
        say((if (sign == '.' && before.trimStart('-').isEmpty()) before + "0" else before) + sign)
    }
    fun back() { say(if (all) "" else latest[0].dropLast(1)); all = false }
    fun flip() { val now = latest[0]; say(if (now.startsWith("-")) now.drop(1) else "-$now") }
    Box(
        modifier.height(34.dp).background(c.raised, Rounded).border(1.dp, if (wrong) c.warning else if (has) c.accent else c.line, Rounded)
            .focusRequester(request).onFocusChanged { if (it.isFocused && !has) all = true; has = it.isFocused }
            .onKeyEvent { e -> // a real keyboard works too
                if (e.type != KeyEventType.KeyDown) return@onKeyEvent false
                val sign = e.utf16CodePoint.takeIf { it > 32 }?.toChar()
                when {
                    e.key == Key.Enter || e.key == Key.NumPadEnter -> onEnter()
                    e.key == Key.Backspace -> back()
                    sign == null -> return@onKeyEvent false
                    sign.isDigit() -> put(sign)
                    sign == '.' || sign == ',' -> put('.')
                    sign == '-' && (all || latest[0].isEmpty()) -> { all = false; say("-") }
                    else -> { val before = if (all) "" else latest[0]; all = false; say(before + sign); onLetters() }
                }
                true
            }
            .focusable().pointerInput(Unit) { detectTapGestures { if (has) all = !all else request.requestFocus() } }
            .semantics { contentDescription = name },
        Alignment.Center,
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Label(text, if (has && all) Modifier.background(c.accent.copy(alpha = 0.35f)) else Modifier, 14, if (wrong) c.warning else c.text)
            if (has && !all) Spacer(Modifier.padding(start = 1.dp).size(1.5.dp, 18.dp).background(c.accent))
        }
        if (unit.isNotEmpty()) Label(unit, Modifier.align(Alignment.CenterEnd).padding(end = 6.dp), 11, c.dim)
        if (has) {
            BackHandler { focus.clearFocus() }
            Keypad(::put, ::back, ::flip, onLetters, onDone)
        }
    }
}

@Composable
private fun Keypad(put: (Char) -> Unit, back: () -> Unit, flip: () -> Unit, letters: () -> Unit, done: () -> Unit) {
    val c = LocalPalette.current
    val gap = with(LocalDensity.current) { 14.dp.roundToPx() }
    val place = remember(gap) {
        object : PopupPositionProvider { // at the side, so that the window with the field stays free
            override fun calculatePosition(anchorBounds: IntRect, windowSize: IntSize, layoutDirection: LayoutDirection, popupContentSize: IntSize): IntOffset {
                val far = gap * 9 // the label and the button in front of the field
                val left = anchorBounds.left - far - popupContentSize.width
                val x = if (left >= gap) left else (anchorBounds.right + far).coerceAtMost(windowSize.width - popupContentSize.width)
                return IntOffset(x.coerceAtLeast(0), (anchorBounds.top - popupContentSize.height / 3).coerceIn(0, (windowSize.height - popupContentSize.height).coerceAtLeast(0)))
            }
        }
    }
    Popup(place, properties = PopupProperties(focusable = false)) {
        Column(Modifier.shadow(6.dp, Rounded).background(c.panel, Rounded).border(1.dp, c.line, Rounded).pointerInput(Unit) {}.padding(6.dp), Arrangement.spacedBy(5.dp)) {
            for (row in ROWS) Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                for (k in row) {
                    val about = when (k) { '<' -> "Erase"; '~' -> "Change sign"; 'x' -> "Keyboard"; '!' -> "Done"; else -> "Key $k" }
                    Pressable({ when (k) { '<' -> back(); '~' -> flip(); 'x' -> letters(); '!' -> done(); else -> put(k) } }, Modifier.size(50.dp, 46.dp), idle = if (k == '!') c.accent else c.raised, border = c.line) {
                        val ink = if (k == '!') c.onAccent else c.text
                        Box(Modifier.semantics { contentDescription = about }) {
                            when (k) {
                                '<' -> Glyph("erase", ink, c.accent, 24.dp)
                                'x' -> Glyph("fx", ink, c.accent, 22.dp)
                                '!' -> Glyph("check", ink, ink, 24.dp)
                                '~' -> Label("+/−", size = 15, color = ink)
                                else -> Label(k.toString(), size = 18, color = ink)
                            }
                        }
                    }
                }
            }
        }
    }
}
private val ROWS = listOf("789<", "456~", "123x", "0.!")
