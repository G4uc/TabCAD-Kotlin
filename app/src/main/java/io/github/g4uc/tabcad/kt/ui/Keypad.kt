package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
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
import androidx.compose.ui.input.key.isAltPressed
import androidx.compose.ui.input.key.isCtrlPressed
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.key.utf16CodePoint
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionOnScreen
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
import io.github.g4uc.tabcad.kt.Form
import io.github.g4uc.tabcad.kt.trace

/**
 * A field for a number or an expression. It has its own small keypad beside it, so the keyboard of Android stays
 * closed and nothing is covered. [onLetters] asks for the real keyboard, for functions and the like.
 */
@Composable
internal fun NumberField(text: String, onText: (String) -> Unit, name: String, modifier: Modifier, unit: String, wrong: Boolean, focused: Boolean, parameters: List<String>, onLetters: () -> Unit, onEnter: () -> Unit, onDone: () -> Unit) {
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    val request = remember { FocusRequester() }
    var has by remember { mutableStateOf(false) }
    var all by remember { mutableStateOf(true) } // the next digit replaces the whole number
    val latest = remember { arrayOf(text) } // two quick digits can come before the next drawing brings the new text
    latest[0] = text
    fun say(new: String) { latest[0] = new; all = false; onText(new) }
    if (focused) LaunchedEffect(Unit) { request.requestFocus() }
    fun put(sign: Char) {
        val now = latest[0]
        if (sign in "+-*/)") { if (now.isNotEmpty() || sign == '-') say(now + sign); return } // goes on with what is there
        val before = if (all) "" else now
        val number = before.takeLastWhile { it.isDigit() || it == '.' }
        if (sign == '.' && '.' in number) return
        say((if (sign == '.' && number.isEmpty()) before + "0" else before) + sign)
    }
    fun insert(parameter: String) = say((if (all) "" else latest[0]) + parameter)
    fun back() {
        val now = latest[0]
        val whole = parameters.filter { now.endsWith(it) && now.dropLast(it.length).lastOrNull()?.let { b -> b.isLetterOrDigit() || b == '_' } != true }.maxByOrNull { it.length }
        say(if (all) "" else now.dropLast(whole?.length ?: 1))
    }
    fun flip() {
        val now = latest[0]
        val keep = all
        say(if (Form.number(now) != null || now.isEmpty()) { if (now.startsWith("-")) now.drop(1) else "-$now" } else if (now.startsWith("-(") && now.endsWith(")")) now.drop(2).dropLast(1) else "-($now)")
        all = keep && now.isNotEmpty()
    }
    Box(
        modifier.height(34.dp).background(c.raised, Rounded).border(1.dp, if (wrong) c.warning else if (has) c.accent else c.line, Rounded)
            .focusRequester(request).onFocusChanged { if (it.isFocused && !has) all = true; has = it.isFocused }
            .onKeyEvent { e -> // a real keyboard works too
                if (e.type != KeyEventType.KeyDown) return@onKeyEvent false
                val sign = e.utf16CodePoint.takeIf { it >= 32 && it != 127 }?.toChar()
                when {
                    e.key == Key.Enter || e.key == Key.NumPadEnter -> onEnter()
                    e.key == Key.Backspace -> back()
                    sign == null || e.isCtrlPressed || e.isAltPressed -> return@onKeyEvent false
                    sign == '-' && all -> say("-")
                    sign.isDigit() || sign in ".+-*/)" -> put(sign)
                    sign == ',' && latest[0].none { it == '(' } -> put('.')
                    else -> say((if (all) "" else latest[0]) + sign)
                }
                true
            }
            .focusable().pointerInput(Unit) { detectTapGestures { if (has) all = !all else request.requestFocus() } }
            .semantics { contentDescription = name },
        Alignment.Center,
    ) {
        // Of a long expression the end is seen, where it goes on
        Row(Modifier.padding(horizontal = 6.dp).horizontalScroll(rememberScrollState(), enabled = false, reverseScrolling = true), verticalAlignment = Alignment.CenterVertically) {
            Label(shown(text), if (has && all) Modifier.background(c.accent.copy(alpha = 0.35f)) else Modifier, 14, if (wrong) c.warning else c.text)
            if (has && !all) Spacer(Modifier.padding(start = 1.dp).size(1.5.dp, 18.dp).background(c.accent))
        }
        if (unit.isNotEmpty() && (text.isEmpty() || Form.number(text) != null)) Label(unit, Modifier.align(Alignment.CenterEnd).padding(end = 6.dp), 11, c.dim)
        if (has) {
            BackHandler { focus.clearFocus() }
            Keypad(shown(text), parameters, ::put, ::insert, ::back, ::flip, onLetters, onDone)
        }
    }
}
private fun shown(text: String) = text.replace('*', '×').replace('/', '÷')

@Composable
private fun Keypad(text: String, parameters: List<String>, put: (Char) -> Unit, insert: (String) -> Unit, back: () -> Unit, flip: () -> Unit, letters: () -> Unit, done: () -> Unit) {
    val c = LocalPalette.current
    val gap = with(LocalDensity.current) { 14.dp.roundToPx() }
    val place = remember(gap) {
        object : PopupPositionProvider { // at the side, so that the window with the field stays free
            private var opened: Pair<List<Int>, IntOffset>? = null // the keys stay under the fingers when the field moves up or down
            override fun calculatePosition(anchorBounds: IntRect, windowSize: IntSize, layoutDirection: LayoutDirection, popupContentSize: IntSize): IntOffset {
                val room = listOf(anchorBounds.left, windowSize.width, windowSize.height, popupContentSize.width, popupContentSize.height)
                opened?.let { (before, there) -> if (before == room) return there }
                val far = gap * 9 // the label and the button in front of the field
                val left = anchorBounds.left - far - popupContentSize.width
                val right = anchorBounds.right + far
                val last = IntOffset((windowSize.width - popupContentSize.width).coerceAtLeast(0), (windowSize.height - popupContentSize.height).coerceAtLeast(0))
                val there = if (left >= gap || right <= last.x) IntOffset(if (left >= gap) left else right, (anchorBounds.top - popupContentSize.height / 3).coerceIn(0, last.y))
                else { // no room at the sides of a narrow screen, so above the field or below it
                    val above = anchorBounds.top - gap - popupContentSize.height
                    IntOffset(last.x, if (above >= 0) above else (anchorBounds.bottom + gap).coerceAtMost(last.y))
                }
                opened = room to there
                return there
            }
        }
    }
    @Composable
    fun Key(k: Char, height: Int = 46) {
        val about = when (k) { '<' -> "Erase"; '~' -> "Change sign"; 'x' -> "Keyboard"; '!' -> "Done"; '+' -> "Plus"; '-' -> "Minus"; '*' -> "Times"; '/' -> "Divided by"; else -> "Key $k" }
        val sign = k in "+-*/()"
        Pressable({ when (k) { '<' -> back(); '~' -> flip(); 'x' -> letters(); '!' -> done(); else -> put(k) } }, Modifier.size(50.dp, height.dp), idle = if (k == '!') c.accent else if (sign) c.panel else c.raised, border = c.line) {
            val ink = if (k == '!') c.onAccent else if (sign) c.accent else c.text
            Box(Modifier.semantics { contentDescription = about }) {
                when (k) {
                    '<' -> Glyph("erase", ink, c.accent, 24.dp)
                    '!' -> Glyph("check", ink, ink, 24.dp)
                    'x' -> Label("abc", size = 14, color = ink)
                    '~' -> Label("+/−", size = 15, color = ink)
                    '-' -> Label("−", size = 18, color = ink)
                    else -> Label(shown(k.toString()), size = 18, color = ink)
                }
            }
        }
    }
    val density = LocalDensity.current
    Popup(place, properties = PopupProperties(focusable = false)) {
        Scaled(density) {
            Column(Modifier.onGloballyPositioned { val p = it.positionOnScreen(); trace("keypad at ${p.x.toInt()} ${p.y.toInt()}") }.shadow(6.dp, Rounded).background(c.panel, Rounded).border(1.dp, c.line, Rounded).pointerInput(Unit) {}.padding(6.dp), Arrangement.spacedBy(5.dp)) {
                // The whole expression, which is too long for the field. The line is always there, so that the keys stay where they are.
                Box(Modifier.width(325.dp).height(24.dp).padding(horizontal = 6.dp), Alignment.CenterEnd) { Row(Modifier.horizontalScroll(rememberScrollState(), enabled = false, reverseScrolling = true)) { Label(text, size = 15) } }
                Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                    for (column in COLUMNS) Column(verticalArrangement = Arrangement.spacedBy(5.dp)) { for (k in column) Key(k, if (k == '!') 97 else 46) }
                }
                if (parameters.isNotEmpty()) Row(Modifier.width(325.dp).horizontalScroll(rememberScrollState()), Arrangement.spacedBy(5.dp)) {
                    for (p in parameters) Pressable({ insert(p) }, Modifier.height(38.dp), idle = c.hover, border = c.line, hint = "Parameter $p") { Label(p, Modifier.padding(horizontal = 12.dp), 14) }
                }
            }
        }
    }
}
private val COLUMNS = listOf("7410", "852.", "963x", "+-*/", "()", "<~!")
