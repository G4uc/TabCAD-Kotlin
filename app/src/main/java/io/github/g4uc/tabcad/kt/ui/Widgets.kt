package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.hoverable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsHoveredAsState
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.ime
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.findRootCoordinates
import androidx.compose.ui.layout.layout
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.Popup
import androidx.compose.ui.window.PopupProperties
import kotlinx.coroutines.delay

val Rounded = RoundedCornerShape(4.dp)

@Composable
fun Label(text: String, modifier: Modifier = Modifier, size: Int = 13, color: Color = LocalPalette.current.text, bold: Boolean = false, lines: Int = 1, align: TextAlign = TextAlign.Start, font: FontFamily? = null) {
    BasicText(text, modifier, TextStyle(color = color, fontSize = size.sp, fontWeight = if (bold) FontWeight.SemiBold else FontWeight.Normal, fontFamily = font, textAlign = align),
        overflow = TextOverflow.Ellipsis, maxLines = lines)
}

/** Something to press, with the state colours all controls share. */
@Composable
fun Pressable(
    onClick: () -> Unit, modifier: Modifier = Modifier, enabled: Boolean = true, lit: Boolean = false, hint: String? = null,
    idle: Color = Color.Transparent, border: Color = Color.Transparent, content: @Composable BoxScope.() -> Unit,
) {
    val c = LocalPalette.current
    val source = remember { MutableInteractionSource() }
    val pressed by source.collectIsPressedAsState()
    val hovered by source.collectIsHoveredAsState()
    Box(
        modifier.background(if (pressed) c.pressed else if ((hovered && enabled) || lit) c.hover else idle, Rounded).border(1.dp, border, Rounded)
            .hoverable(source).clickable(source, null, enabled, role = Role.Button, onClick = onClick)
            .then(if (hint != null) Modifier.semantics { contentDescription = hint } else Modifier),
        Alignment.Center,
    ) {
        content()
        if (hint != null) Hint(hint, hovered && !pressed)
    }
}

/** Name of a control while the pen or mouse rests above it. */
@Composable
internal fun Hint(text: String, near: Boolean) {
    var visible by remember { mutableStateOf(false) }
    LaunchedEffect(near) { visible = false; if (near) { delay(600); visible = true } }
    if (!visible) return
    val c = LocalPalette.current
    val drop = with(LocalDensity.current) { 34.dp.roundToPx() }
    val density = LocalDensity.current
    Popup(Alignment.TopCenter, IntOffset(0, drop), properties = PopupProperties(focusable = false)) {
        Scaled(density) { Label(text, Modifier.background(c.raised, Rounded).border(1.dp, c.line, Rounded).padding(8.dp, 5.dp), 12) }
    }
}

@Composable
fun IconButton(glyph: String, hint: String, onClick: () -> Unit, modifier: Modifier = Modifier, enabled: Boolean = true, lit: Boolean = false, size: Dp = 40.dp) {
    val c = LocalPalette.current
    Pressable(onClick, modifier.size(size), enabled, lit, hint) {
        Glyph(glyph, if (enabled) c.text else c.off, if (enabled) c.accent else c.off, 22.dp)
    }
}

/** Ribbon tool: large icon with its name underneath. */
@Composable
fun RibbonTool(glyph: String, name: String, onClick: () -> Unit, enabled: Boolean = true, lit: Boolean = false, width: Dp = 62.dp) {
    val c = LocalPalette.current
    Pressable(onClick, Modifier.widthIn(min = width).height(60.dp), enabled, lit, border = if (lit) c.accent else Color.Transparent) {
        Column(Modifier.padding(horizontal = if (width < 62.dp) 4.dp else 7.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Glyph(glyph, if (enabled) c.text else c.off, if (enabled) c.accent else c.off, 30.dp)
            Spacer(Modifier.height(5.dp))
            Label(name, size = 12, color = if (enabled) c.text else c.off)
        }
    }
}

@Composable
fun DialogButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, primary: Boolean = false, enabled: Boolean = true) {
    val c = LocalPalette.current
    val filled = primary && enabled
    Box(modifier.widthIn(min = 80.dp).height(36.dp).background(if (filled) c.accent else Color.Transparent, Rounded)) {
        Pressable(onClick, Modifier.matchParentSize(), enabled, idle = if (filled) c.accent else if (enabled) c.raised else c.panel, border = if (filled) c.accent else c.line) {}
        Label(text, Modifier.align(Alignment.Center).padding(horizontal = 12.dp), color = if (!enabled) c.off else if (primary) c.onAccent else c.text, align = TextAlign.Center)
    }
}

/** Moves a window up, over the ribbon if need be, as long as the keyboard of Android would cover its lower part. */
@Composable
fun Modifier.aboveKeyboard(): Modifier {
    val keyboard = WindowInsets.ime
    return layout { content, space ->
        val it = content.measure(space)
        val scale: Density = this
        val edge = 4.dp.roundToPx()
        layout(it.width, it.height) {
            val high = keyboard.getBottom(scale)
            val at = coordinates
            val up = if (high == 0 || at == null) 0 else {
                val top = at.positionInRoot().y.toInt()
                (top + it.height + edge - (at.findRootCoordinates().size.height - high)).coerceIn(0, top.coerceAtLeast(0))
            }
            it.place(0, -up)
        }
    }
}

/** Popups and dialogs are windows of their own, which know only the size that Android gives them. */
@Composable
fun Scaled(outside: Density, content: @Composable () -> Unit) = CompositionLocalProvider(LocalDensity provides Density(outside.density, LocalDensity.current.fontScale), content = content)

@Composable
fun ScaledDialog(onClose: () -> Unit, properties: DialogProperties = DialogProperties(), content: @Composable () -> Unit) {
    val density = LocalDensity.current
    Dialog(onClose, properties) { Scaled(density, content) }
}

/** Floating panel over the 3D view; touches on it never reach the model. */
@Composable
fun Panel(modifier: Modifier = Modifier, content: @Composable ColumnScope.() -> Unit) {
    val c = LocalPalette.current
    Column(modifier.shadow(2.dp, Rounded).background(c.panel, Rounded).border(1.dp, c.line, Rounded).pointerInput(Unit) {}, content = content)
}

@Composable
fun MenuPopup(open: Boolean, onClose: () -> Unit, content: @Composable ColumnScope.() -> Unit) {
    if (!open) return
    val c = LocalPalette.current
    val drop = with(LocalDensity.current) { 42.dp.roundToPx() }
    val density = LocalDensity.current
    Popup(Alignment.TopStart, IntOffset(0, drop), onClose, PopupProperties(focusable = true)) {
        Scaled(density) {
            Column(
                Modifier.shadow(6.dp, Rounded).background(c.panel, Rounded).border(1.dp, c.line, Rounded).width(250.dp).verticalScroll(rememberScrollState()).padding(vertical = 4.dp),
                content = content)
        }
    }
}

@Composable
fun MenuItem(text: String, enabled: Boolean = true, onClick: () -> Unit) = PictureItem(text, enabled, null, onClick)

/** The same with a picture in front */
@Composable
fun PictureItem(text: String, enabled: Boolean, glyph: String?, onClick: () -> Unit) {
    val c = LocalPalette.current
    Pressable(onClick, Modifier.fillMaxWidth().height(44.dp), enabled) {
        if (glyph != null) Glyph(glyph, if (enabled) c.text else c.off, if (enabled) c.accent else c.off, 22.dp, Modifier.align(Alignment.CenterStart).padding(start = 10.dp))
        Label(text, Modifier.align(Alignment.CenterStart).padding(start = if (glyph != null) 42.dp else 14.dp, end = 14.dp), 14, if (enabled) c.text else c.off)
    }
}

@Composable
fun MenuLine() = Spacer(Modifier.fillMaxWidth().padding(vertical = 4.dp).height(1.dp).background(LocalPalette.current.line))

@Composable
fun MessageBox(text: String, onClose: () -> Unit, buttons: @Composable () -> Unit) {
    val c = LocalPalette.current
    ScaledDialog(onClose) {
        Column(Modifier.widthIn(max = 420.dp).background(c.panel, RoundedCornerShape(6.dp)).border(1.dp, c.line, RoundedCornerShape(6.dp)).padding(18.dp)) {
            Label(text, size = 15, lines = 8)
            Spacer(Modifier.height(16.dp))
            buttons()
        }
    }
}

fun Modifier.at(x: Dp, y: Dp) = offset(x, y)
