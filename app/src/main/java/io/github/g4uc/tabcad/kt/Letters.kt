package io.github.g4uc.tabcad.kt

import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.Typeface
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.io.File
import java.io.IOException
import kotlin.math.hypot

/** A text in a sketch. [height] is the one of a capital letter; [height] and [angle] can be expressions. */
data class Words(val text: String = "Text", val font: String = "sans", val style: Int = 0, val centred: Boolean = true, val height: String = "10", val angle: String = "0")

/** The outlines of letters in the fonts of Android and in those that the user has added. C++ makes lines and arcs of them, see core/sketch/Text.cpp. */
object Letters {
    /** The names are stored in files. */
    private val FONTS = listOf("black" to "Black", "casual" to "Casual", "condensed" to "Condensed", "cursive" to "Cursive", "mono" to "Mono", "sans" to "Sans", "serif" to "Serif")
    private const val OWN = "own:"
    private const val LARGEST = 40L shl 20
    private val FAMILIES = mapOf("condensed" to "sans-serif-condensed", "black" to "sans-serif-black", "serif" to "serif", "mono" to "monospace", "casual" to "casual", "cursive" to "cursive")
    const val BOLD = 1
    const val ITALIC = 2
    private const val SIZE = 1000f

    // ---- fonts of the user: files in the storage of the app, named like the font ----

    private var folder: File? = null
    private val faces = HashMap<String, Typeface?>()
    /** All fonts with their names, those of the user at the end */
    var fonts by mutableStateOf(FONTS); private set

    fun start(files: File) { folder = File(files, "fonts"); list() }
    private fun list() {
        val own = folder?.listFiles().orEmpty().filter { it.isFile && !it.name.startsWith(".") }.map { it.name }.sortedBy { it.lowercase() }
        fonts = FONTS + own.map { OWN + it to it }
    }
    fun name(font: String) = fonts.firstOrNull { it.first == font }?.second ?: (font.removePrefix(OWN) + " (missing)")
    fun isOwn(font: String) = font.startsWith(OWN)

    /** Keeps a copy of a font file, see [start]. Returns the font; an [IOException] says why it cannot be used. */
    fun add(file: File, fileName: String): String {
        if (file.length() > LARGEST) throw IOException("This file is too large for a font.")
        val head = ByteArray(4).also { b -> file.inputStream().use { it.read(b) } }.joinToString("") { "%02x".format(it) }
        if (head !in setOf("00010000", "4f54544f", "74727565", "74746366")) throw IOException("This is not a TTF or OTF font.")
        val face = runCatching { Typeface.Builder(file).build() }.getOrNull()
        if (face == null || outlineOf(face, "Aa1", 0).isEmpty()) throw IOException("This font cannot be read.")
        val name = fileName.substringBeforeLast('.').map { if (it.isLetterOrDigit() || it in " -_()&+") it else ' ' }.joinToString("").trim().take(60).ifEmpty { "Font" }
        val to = folder?.also { it.mkdirs() } ?: throw IOException("The font cannot be stored.")
        val part = File(to, ".new")
        try {
            file.copyTo(part, true)
            if (!part.renameTo(File(to, name))) throw IOException("The font cannot be stored.")
        } finally { part.delete() }
        return OWN + name
    }
    /** To be called on the main thread after [add] */
    fun added(font: String) { synchronized(faces) { faces.remove(font) }; list() }
    fun remove(font: String) {
        if (!isOwn(font)) return
        folder?.let { File(it, font.removePrefix(OWN)).delete() }
        added(font)
    }

    /** Null when it is a font of the user that is not on this device. */
    private fun own(font: String): Typeface? = synchronized(faces) {
        faces.getOrPut(font) { folder?.let { File(it, font.removePrefix(OWN)) }?.takeIf { it.isFile }?.let { f -> runCatching { Typeface.Builder(f).build() }.getOrNull() } }
    }
    /** To show the name of a font in its own letters; null when it has none for that. */
    fun preview(font: String): Typeface? {
        val face = if (isOwn(font)) own(font) ?: return null else Typeface.create(FAMILIES[font] ?: "sans-serif", Typeface.NORMAL)
        val paint = Paint().apply { typeface = face }
        return face.takeIf { !isOwn(font) || name(font).filter { it.isLetter() }.all { paint.hasGlyph(it.toString()) } }
    }

    /** For every closed line the number of its points and then the points. Capital letters are 1 high, and y goes up. Null when the font is missing. */
    fun outline(text: String, font: String, style: Int): FloatArray? {
        val own = if (isOwn(font)) own(font) ?: return null else null
        return outlineOf(own ?: Typeface.create(FAMILIES[font] ?: "sans-serif", (if (style and BOLD != 0) Typeface.BOLD else 0) or (if (style and ITALIC != 0) Typeface.ITALIC else 0)), text, style)
    }
    private fun outlineOf(face: Typeface, text: String, style: Int): FloatArray {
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
