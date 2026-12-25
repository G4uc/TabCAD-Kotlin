package io.github.g4uc.tabcad.kt

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.pdf.PdfDocument
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import java.io.File
import java.io.FileOutputStream
import kotlin.math.roundToInt

/** The open 2D drawing */
class Sheet(val part: Part) {
    var paper by mutableStateOf<Paper?>(null)
    var dimensioning by mutableStateOf(false)
}

/** What is on the paper; core/drawing in C++ decides it. Everything is in millimetres from the upper left corner. */
class Paper private constructor(data: FloatArray, words: List<String>, val text: String) {
    class Held(val dimension: Boolean, val id: Int, val area: RectF)
    private class Line(val pen: Int, val filled: Boolean, val path: Path)
    private class Word(val pen: Int, val x: Float, val y: Float, val height: Float, val angle: Float, val align: Int, val text: String)

    val width = data[0]
    val height = data[1]
    val scale = data[2]
    val picks = data[3].toInt()
    val view = data[4].toInt()
    val dimension = data[5].toInt()
    val held: List<Held>
    private val lines = ArrayList<Line>()
    private val texts = ArrayList<Word>()

    private val settings = text.lines().filter { ' ' in it }.map { it.substringBefore(' ') to it.substringAfter(' ') }
    /** landscape, first angle, hidden edges, tangent edges, scale */
    private val sheet = settings.firstOrNull { it.first == "sheet" }?.second.orEmpty().split(' ')
    val landscape get() = sheet.getOrNull(0) == "1"
    val firstAngle get() = sheet.getOrNull(1) == "1"
    val hidden get() = sheet.getOrNull(2) == "1"
    val tangent get() = sheet.getOrNull(3) == "1"
    val wantedScale get() = sheet.getOrNull(4) ?: "0"
    val views = settings.filter { it.first == "view" }.mapNotNull { it.second.substringBefore(' ').toIntOrNull() }.toSet()
    val overall = settings.any { it.first == "dimension" && (" w: " in it.second || " h: " in it.second) }
    /** The fields that the title block shows */
    val block = settings.firstOrNull { it.first == "block" }?.second.orEmpty().split(' ').filter { it.isNotEmpty() }
    operator fun get(key: String) = settings.firstOrNull { it.first == key }?.second.orEmpty()

    init {
        val boxes = ArrayList<Held>()
        var word = 0
        var i = 6
        while (i < data.size) when (data[i].toInt()) {
            0 -> {
                val n = data[i + 3].toInt()
                val path = Path()
                for (k in 0 until n) { val x = data[i + 4 + 2 * k]; val y = height - data[i + 5 + 2 * k]; if (k == 0) path.moveTo(x, y) else path.lineTo(x, y) }
                val filled = data[i + 2] != 0f
                if (filled) path.close()
                lines += Line(data[i + 1].toInt(), filled, path)
                i += 4 + 2 * n
            }
            1 -> { texts += Word(data[i + 1].toInt(), data[i + 2], height - data[i + 3], data[i + 4], -data[i + 5], data[i + 6].toInt(), words.getOrElse(word++) { "" }); i += 7 }
            else -> { boxes += Held(data[i + 1] != 0f, data[i + 2].toInt(), RectF(data[i + 3], height - data[i + 6], data[i + 5], height - data[i + 4])); i += 7 }
        }
        held = boxes
    }

    /** What is under a point: a number before the view that it lies on. */
    fun at(x: Float, y: Float, reach: Float) = held.sortedByDescending { it.dimension }.firstOrNull { x > it.area.left - reach && x < it.area.right + reach && y > it.area.top - reach && y < it.area.bottom + reach }

    /** Draws in millimetres. No line gets thinner than [finest]. */
    fun draw(canvas: Canvas, finest: Float = 0f) {
        val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG or Paint.LINEAR_TEXT_FLAG)
        paint.strokeCap = Paint.Cap.BUTT
        paint.strokeJoin = Paint.Join.ROUND
        for (l in lines) {
            paint.color = COLORS[l.pen]
            paint.style = if (l.filled) Paint.Style.FILL else Paint.Style.STROKE
            paint.strokeWidth = maxOf(WIDTHS[l.pen], finest)
            paint.pathEffect = if (l.filled) null else DASHES[l.pen]
            canvas.drawPath(l.path, paint)
        }
        paint.style = Paint.Style.FILL
        paint.pathEffect = null
        for (t in texts) {
            paint.color = COLORS[t.pen]
            paint.textSize = t.height / CAPITALS
            paint.textAlign = when (t.align) { 0 -> Paint.Align.LEFT; 1 -> Paint.Align.CENTER; else -> Paint.Align.RIGHT }
            canvas.save()
            canvas.rotate(t.angle, t.x, t.y)
            canvas.drawText(t.text, t.x, t.y, paint)
            canvas.restore()
        }
    }

    /** One page in the real size, with lines and letters that stay sharp */
    fun pdf(file: File) {
        val points = 72f / 25.4f
        val pdf = PdfDocument()
        try {
            val page = pdf.startPage(PdfDocument.PageInfo.Builder((width * points).roundToInt(), (height * points).roundToInt(), 1).create())
            page.canvas.scale(points, points)
            draw(page.canvas)
            pdf.finishPage(page)
            FileOutputStream(file).use(pdf::writeTo)
        } finally {
            pdf.close()
        }
    }

    companion object {
        /** Kernel thread only; null when the part has no drawing. */
        fun read(doc: Long, chosen: Boolean): Paper? {
            val words = arrayOfNulls<String>(2)
            val data = Native.plot(doc, chosen, words)
            return if (data.size < 6) null else Paper(data, words[0].orEmpty().split('\n'), words[1].orEmpty())
        }
        // The order of Pen in core/drawing/Drawing.h: visible, hidden, tangent, centre, dimension, frame, border, picked, lost
        private val WIDTHS = floatArrayOf(0.5f, 0.25f, 0.18f, 0.18f, 0.18f, 0.25f, 0.5f, 0.7f, 0.3f)
        private val COLORS = IntArray(9) { if (it == 7) 0xFF0B84E8.toInt() else if (it == 8) 0xFFD32F2F.toInt() else Color.BLACK }
        private val DASHES = Array<DashPathEffect?>(9) { if (it == 1) DashPathEffect(floatArrayOf(3f, 1.5f), 0f) else if (it == 3) DashPathEffect(floatArrayOf(8f, 1.5f, 1.5f, 1.5f), 0f) else null }
        private const val CAPITALS = 0.711f // height of capital letters in the font of Android
    }
}
