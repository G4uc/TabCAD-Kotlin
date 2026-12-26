package io.github.g4uc.tabcad.kt

import android.content.res.Configuration
import kotlin.math.pow

/** The secondary colour with all that belongs to it, see [Accent]. */
data class Shades(val light: Int, val dark: Int, val view: Int, val errorLight: Int, val errorDark: Int, val errorView: Int, val outline: Int, val frame: Int) {
    companion object {
        private fun mixed(a: Int, b: Int, t: Double): Int = listOf(16, 8, 0).fold(0) { rgb, s -> rgb or (Math.round((a shr s and 255) * (1 - t) + (b shr s and 255) * t).toInt() shl s) }
        /** [rgb], made darker or lighter as little as needed until it can be seen on [back] */
        private fun seen(rgb: Int, to: Int, back: Int, least: Double) = (0..50).map { mixed(rgb, to, it / 50.0) }.firstOrNull { contrast(it, back) >= least } ?: to
        /** The first of these that nobody takes for [accent] */
        private fun error(accent: Int, vararg of: Int) = of.firstOrNull { apart(it, accent) >= 45 } ?: of.maxBy { apart(it, accent) }

        /** For a colour of the user: every window has to stay readable, and what is wrong has to look different from what is selected. */
        fun of(rgb: Int): Shades {
            val light = seen(rgb, 0x000000, 0xF7F8F9, 3.9)
            val dark = seen(rgb, 0xFFFFFF, 0x2B323C, 4.5)
            val view = seen(rgb, 0xFFFFFF, 0x20252D, 2.2) // an ordinary edge is nearly black
            val pale = contrast(view, 0xE8ECF0) < 2 || apart(view, 0x9AA2AC) < 40 // it would be lost on the light background, or on the part
            return Shades(light, dark, view, error(light, 0xD64545, 0x6A2BD0, 0x8A4B00, 0xB0008E), error(dark, 0xF06060, 0xFFC21A, 0xE070FF), error(view, 0xE01A1A, 0x6A28E0, 0xB000C8),
                if (pale) 0x20252D else -1, if (apart(view, 0xCC7A0D) < 45) 0x0A7F8C else -1)
        }
    }
}

/**
 * The secondary colour: what is selected, switched on or can be taken. [light] and [dark] are for the windows of these
 * styles, [view] for the lines in the 3D view. Wrong lines get another colour than red where red would be too close.
 */
enum class Accent(val light: Int, val dark: Int, val view: Int, val errorLight: Int = 0xD64545, val errorDark: Int = 0xF06060, val errorView: Int = 0xE01A1A,
    val outline: Int = -1, val frame: Int = -1) {
    Blue(0x0B84BF, 0x38ABDF, 0x0D6BE6), // as it always was
    Purple(0x7E45C8, 0xB48CF2, 0x8A3FE0),
    Green(0x2B8A3E, 0x55C46B, 0x128A34),
    Teal(0x08857E, 0x35C2B7, 0x00A096),
    Yellow(0x8F7000, 0xF2CC3D, 0xFFD21F, outline = 0x20252D, frame = 0x0A7F8C),
    Orange(0xC45A00, 0xFF9A3D, 0xF07000, 0xB0008E, 0xE070FF, 0xB000C8, frame = 0x0A7F8C),
    Red(0xC92A2A, 0xFF6B6B, 0xE01A1A, 0x6A2BD0, 0xFFC21A, 0x6A28E0),
    Pink(0xC7357F, 0xFF82BC, 0xF0308F, 0x8A4B00, 0xFFC21A, 0x6A28E0),
    White(0x4A5663, 0xFFFFFF, 0xFFFFFF, outline = 0x20252D);

    val shades get() = Shades(light, dark, view, errorLight, errorDark, errorView, outline, frame)
}

/** Own colours for High contrast, null = the usual one */
data class Strong(val back: Int? = null, val ink: Int? = null, val accent: Int? = null, val error: Int? = null) {
    val isUsual get() = this == Strong()
    fun text() = listOf(back, ink, accent, error).joinToString(",") { if (it == null) "" else "%06X".format(it) }
    fun backOf(dark: Boolean) = back ?: if (dark) 0x000000 else 0xFFFFFF
    fun inkOf(dark: Boolean) = ink ?: if (dark) 0xFFFFFF else 0x000000
    fun accentOf(dark: Boolean) = accent ?: if (dark) 0xFFD400 else 0x0033CC
    fun errorOf(dark: Boolean) = error ?: if (dark) 0xFF6B6B else 0xC00000

    /** Why these colours cannot be used together, or null */
    fun problem(dark: Boolean): String? {
        val back = backOf(dark)
        val ink = inkOf(dark)
        val accent = accentOf(dark)
        val error = errorOf(dark)
        return when {
            (light(back) > light(ink)) == dark -> if (dark) "In the dark style the background has to be darker than the lines" else "In the light style the background has to be lighter than the lines"
            contrast(ink, back) < 7 -> "Lines and text are too close to the background"
            contrast(accent, back) < 3 -> "Selected is too close to the background"
            contrast(error, back) < 3 -> "Error is too close to the background"
            apart(accent, error) < 45 -> "Selected and Error are too close to each other"
            apart(accent, ink) < 30 -> "Selected is too close to lines and text"
            apart(error, ink) < 30 -> "Error is too close to lines and text"
            else -> null
        }
    }

    companion object {
        fun read(text: String?) = text.orEmpty().split(',').map { it.toIntOrNull(16) }.let { Strong(it.getOrNull(0), it.getOrNull(1), it.getOrNull(2), it.getOrNull(3)) }
    }
}

/** How the app looks. The settings change it as a whole, with Apply. */
data class Look(
    val theme: String = "", // "light", "dark" or empty: like the system
    val accent: Accent = Accent.Blue,
    val ownAccent: Int? = null, // a colour of the user in place of [accent]
    val icon: Int = Accent.Blue.view, // the colour that was asked for on the home screen, see [HomeIcon]
    val contrast: Boolean = false,
    val strongLight: Strong = Strong(),
    val strongDark: Strong = Strong(),
    val endlessGrid: Boolean = true,
    val scale: Float = 0f, // of the interface, 0 = as the screen needs it
) {
    val isUsualAccent get() = ownAccent == null && accent == Accent.Blue
    val shades get() = ownAccent?.let(Shades::of) ?: accent.shades
    fun strong(dark: Boolean) = if (dark) strongDark else strongLight
    fun with(strong: Strong, dark: Boolean) = if (dark) copy(strongDark = strong) else copy(strongLight = strong)

    /** For the 3D view, in the order of OwnColors in render/SceneRenderer.h; -1 = the usual one */
    fun viewColors(dark: Boolean): IntArray {
        val own = strong(dark)
        return if (contrast) intArrayOf(own.back ?: -1, own.ink ?: -1, own.accent ?: -1, own.error ?: -1, -1, -1)
        else if (isUsualAccent) IntArray(6) { -1 }
        else shades.run { intArrayOf(-1, -1, view, errorView, outline, frame) }
    }

    companion object {
        /** Phones and small tablets get everything a little smaller, so that the part keeps enough room. */
        fun usualScale(c: Configuration) = (c.smallestScreenWidthDp / 640f).coerceIn(0.75f, 1f)
        const val SMALLEST = 0.6f
        /** Up to where the windows still fit on this screen */
        fun largestScale(c: Configuration) = (c.smallestScreenWidthDp / 480f).coerceIn(usualScale(c), 1.5f)
    }
}

private fun linear(c: Int): Double { val v = c / 255.0; return if (v <= 0.04045) v / 12.92 else ((v + 0.055) / 1.055).pow(2.4) }
/** How light a colour is for the eye, 0 to 1 */
fun light(rgb: Int) = 0.2126 * linear(rgb shr 16 and 255) + 0.7152 * linear(rgb shr 8 and 255) + 0.0722 * linear(rgb and 255)
/** 1 = the same, 21 = black on white; text needs 4.5 */
fun contrast(a: Int, b: Int) = (maxOf(light(a), light(b)) + 0.05) / (minOf(light(a), light(b)) + 0.05)
/** How different two colours look (CIE76); below 10 they are nearly the same */
fun apart(a: Int, b: Int): Double {
    fun lab(rgb: Int): DoubleArray {
        val r = linear(rgb shr 16 and 255)
        val g = linear(rgb shr 8 and 255)
        val b = linear(rgb and 255)
        fun f(t: Double) = if (t > 0.008856) t.pow(1 / 3.0) else 7.787 * t + 16 / 116.0
        val x = f((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.9505)
        val y = f(0.2126 * r + 0.7152 * g + 0.0722 * b)
        val z = f((0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.089)
        return doubleArrayOf(116 * y - 16, 500 * (x - y), 200 * (y - z))
    }
    val p = lab(a)
    val q = lab(b)
    return kotlin.math.sqrt((0..2).sumOf { (p[it] - q[it]) * (p[it] - q[it]) })
}
