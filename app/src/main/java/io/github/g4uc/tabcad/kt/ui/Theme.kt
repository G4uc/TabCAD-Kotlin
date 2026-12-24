package io.github.g4uc.tabcad.kt.ui

import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color

@Immutable
class Palette(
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
) {
    val onAccent = Color.White
    val warning = Color(0xFFD64545)
}

val LightPalette = Palette(
    false, bar = Color(0xFFE4E8EC), panel = Color(0xFFF7F8F9), raised = Color(0xFFFFFFFF), hover = Color(0xFFDCEBF5),
    pressed = Color(0xFFBFDCEE), line = Color(0xFFCDD4DA), text = Color(0xFF2B3440), dim = Color(0xFF66727F),
    off = Color(0xFFAEB7C0), accent = Color(0xFF0B84BF))
val DarkPalette = Palette(
    true, bar = Color(0xFF20252D), panel = Color(0xFF2B323C), raised = Color(0xFF363F4B), hover = Color(0xFF3F4A58),
    pressed = Color(0xFF4B5868), line = Color(0xFF414B58), text = Color(0xFFE6EAEE), dim = Color(0xFF9BA7B4),
    off = Color(0xFF5F6B78), accent = Color(0xFF38ABDF))

val LocalPalette = staticCompositionLocalOf { LightPalette }
