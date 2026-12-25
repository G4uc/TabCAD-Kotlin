package io.github.g4uc.tabcad.kt

import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.Typeface
import kotlin.math.hypot

/** A text in a sketch. [height] is the one of a capital letter; [height] and [angle] can be expressions. */
data class Words(val text: String = "Text", val font: String = "sans", val style: Int = 0, val centred: Boolean = true, val height: String = "10", val angle: String = "0")

/** The outlines of letters in the fonts of Android. C++ makes lines and arcs of them, see core/sketch/Text.cpp. */
object Letters {
    /** The names are stored in files. */
    val FONTS = listOf("sans" to "Sans", "condensed" to "Condensed", "black" to "Black", "serif" to "Serif", "mono" to "Mono", "casual" to "Casual", "cursive" to "Cursive")
    private val FAMILIES = mapOf("condensed" to "sans-serif-condensed", "black" to "sans-serif-black", "serif" to "serif", "mono" to "monospace", "casual" to "casual", "cursive" to "cursive")
    const val BOLD = 1
    const val ITALIC = 2
    private const val SIZE = 1000f

    /** For every closed line the number of its points and then the points. Capital letters are 1 high, and y goes up. */
    fun outline(text: String, font: String, style: Int): FloatArray {
        val face = Typeface.create(FAMILIES[font] ?: "sans-serif", (if (style and BOLD != 0) Typeface.BOLD else 0) or (if (style and ITALIC != 0) Typeface.ITALIC else 0))
        val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG).apply {
            typeface = face
            textSize = SIZE
            hinting = Paint.HINTING_OFF
            isFakeBoldText = style and BOLD != 0 && !face.isBold
            textSkewX = if (style and ITALIC != 0 && !face.isItalic) -0.25f else 0f
        }
        val capital = Rect().also { paint.getTextBounds("H", 0, 1, it) }.height().toFloat().takeIf { it > 0 } ?: (SIZE * 0.7f)
        val path = Path()
        paint.getTextPath(text, 0, text.length, 0f, 0f, path)
        path.op(Path(), Path.Op.UNION) // letters and parts of letters that overlap become one
        val p = path.approximate(0.0001f * SIZE) // how far along the path, x, y
        val out = ArrayList<Float>(p.size)
        var head = -1
        var i = 0
        while (i + 2 < p.size) {
            val x = p[i + 1] / capital
            val y = -p[i + 2] / capital
            // The path jumps to the next line where it gets no longer.
            val jumps = i > 0 && p[i] == p[i - 3] && hypot(p[i + 1] - p[i - 2], p[i + 2] - p[i - 1]) > 0.5f
            if (head < 0 || jumps) { head = out.size; out += 0f }
            out += x
            out += y
            out[head] += 1f
            i += 3
        }
        return out.toFloatArray()
    }
}
