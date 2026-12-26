package io.github.g4uc.tabcad.kt.ui

import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.graphics.toArgb
import io.github.g4uc.tabcad.kt.Look
import io.github.g4uc.tabcad.kt.apart
import io.github.g4uc.tabcad.kt.contrast

@Immutable
data class Palette(
    val dark: Boolean,
    val bar: Color, // top bar with document tabs
    val panel: Color, // ribbon, browser, timeline
    val raised: Color,
    val hover: Color,
    val pressed: Color,
    val line: Color,
    val text: Color,
    val dim: Color,
    val off: Color,
    val accent: Color,
    val onAccent: Color = Color.White,
    val warning: Color = Color(0xFFD64545),
    val contrast: Boolean = false,
    val own: Boolean = false, // the accent is not the usual one
    val mark: Color = Color(0xFF0B84E8), // on white paper, in every style
    val halo: Color? = null, // around a selected line of a sketch
    val selected: Color = accent, // such a line
)

val LightPalette = Palette(
    false, bar = Color(0xFFE4E8EC), panel = Color(0xFFF7F8F9), raised = Color(0xFFFFFFFF), hover = Color(0xFFDCEBF5),
    pressed = Color(0xFFBFDCEE), line = Color(0xFFCDD4DA), text = Color(0xFF2B3440), dim = Color(0xFF66727F),
    off = Color(0xFFAEB7C0), accent = Color(0xFF0B84BF))
val DarkPalette = Palette(
    true, bar = Color(0xFF20252D), panel = Color(0xFF2B323C), raised = Color(0xFF363F4B), hover = Color(0xFF3F4A58),
    pressed = Color(0xFF4B5868), line = Color(0xFF414B58), text = Color(0xFFE6EAEE), dim = Color(0xFF9BA7B4),
    off = Color(0xFF5F6B78), accent = Color(0xFF38ABDF))

private val StrongLight = Palette(
    false, bar = Color.White, panel = Color.White, raised = Color.White, hover = Color(0xFFFFE28A), pressed = Color(0xFFFFC83D),
    line = Color.Black, text = Color.Black, dim = Color(0xFF1C1C1C), off = Color(0xFF757575), accent = Color(0xFF0033CC),
    warning = Color(0xFFC00000), contrast = true)
private val StrongDark = Palette(
    true, bar = Color.Black, panel = Color.Black, raised = Color.Black, hover = Color(0xFF4A3F00), pressed = Color(0xFF7A6800),
    line = Color.White, text = Color.White, dim = Color(0xFFE4E4E4), off = Color(0xFF8E8E8E), accent = Color(0xFFFFD400),
    onAccent = Color.Black, warning = Color(0xFFFF6B6B), contrast = true)

fun solid(rgb: Int) = Color(0xFF000000.toInt() or rgb)
/** What can be read on [color] */
private fun on(color: Color) = if (contrast(color.toArgb() and 0xFFFFFF, 0xFFFFFF) >= 3) Color.White else Color(0xFF14181D)

fun paletteFor(dark: Boolean, look: Look): Palette {
    if (look.contrast) {
        val usual = if (dark) StrongDark else StrongLight
        val own = look.strong(dark)
        if (own.isUsual) return usual
        val back = solid(own.backOf(dark))
        val ink = solid(own.inkOf(dark))
        val accent = solid(own.accentOf(dark))
        return usual.copy(bar = back, panel = back, raised = back, hover = lerp(back, accent, 0.3f), pressed = lerp(back, accent, 0.5f), line = ink, text = ink, dim = lerp(ink, back, 0.1f),
            off = lerp(ink, back, 0.45f), accent = accent, onAccent = on(accent), warning = solid(own.errorOf(dark)), own = own.accent != null, halo = if (own.accent != null) accent.copy(alpha = 0.35f) else null, selected = accent)
    }
    val usual = if (dark) DarkPalette else LightPalette
    if (look.isUsualAccent) return usual
    val a = look.shades
    val accent = solid(if (dark) a.dark else a.light)
    val white = apart(if (dark) a.dark else a.light, usual.text.toArgb() and 0xFFFFFF) < 30 // too close to an ordinary line
    return usual.copy(hover = if (dark) usual.hover else lerp(Color.White, accent, 0.15f), pressed = if (dark) usual.pressed else lerp(Color.White, accent, 0.28f),
        accent = accent, onAccent = on(accent), warning = solid(if (dark) a.errorDark else a.errorLight), own = true, mark = solid(a.light),
        halo = if (white) (if (dark) Color(0xFF7F8C9A) else Color(0xFF2B3440)) else accent.copy(alpha = 0.35f), selected = if (white) Color.White else accent)
}

val LocalPalette = staticCompositionLocalOf { LightPalette }
