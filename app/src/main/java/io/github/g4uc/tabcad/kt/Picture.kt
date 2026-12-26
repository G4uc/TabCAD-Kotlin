package io.github.g4uc.tabcad.kt

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.ColorSpace
import android.graphics.ImageDecoder
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import java.io.File
import java.util.Locale
import kotlinx.coroutines.Job

/** The outlines that were found in a picture; the same places as in it, y goes down. */
class Outlines(points: FloatArray, val svg: String, about: DoubleArray) {
    val level = about[0].toFloat()
    val curves = about[1].toInt()
    val count = about[2].toInt()
    val full = about[3] != 0.0
    val path = Path().apply {
        fillType = Path.FillType.EVEN_ODD
        var i = 0
        while (i < points.size) {
            val n = points[i++].toInt()
            for (k in 0 until n) { if (k == 0) moveTo(points[i], points[i + 1]) else lineTo(points[i], points[i + 1]); i += 2 }
            if (n > 0) close()
        }
    }
}

/** The Picture tab of a part: a picture that is made ready for a sketch, or to lie on a plane. */
class Picture(val part: Part) {
    enum class Tool { Look, Crop, Erase, Draw, Measure }
    /** What belongs to the drawing in it. The numbers are those of TraceOptions::Shape in C++. */
    enum class Shape { Dark, Light, Solid }
    class Stroke(val erase: Boolean, val radius: Float, val at: List<Offset>)
    /** What Undo brings back; all places are in pixels of the turned picture. [mm]: for one pixel */
    data class Edit(val turns: Int, val crop: Rect?, val strokes: List<Stroke>, val mm: Double)

    /** The tab is open; the picture stays when it is closed. */
    var open = true
    var name by mutableStateOf(""); private set
    private var original: Bitmap? = null
    /** Turned, without the other changes */
    var bitmap by mutableStateOf<Bitmap?>(null); private set
    var edit by mutableStateOf(Edit(0, null, emptyList(), 1.0)); private set
    var before by mutableStateOf(emptyList<Edit>()); private set
    var after by mutableStateOf(emptyList<Edit>()); private set
    var tool by mutableStateOf(Tool.Look)
    var brush by mutableFloatStateOf(12f) // pixels
    var shape by mutableStateOf(Shape.Dark)
    var level by mutableFloatStateOf(-1f) // less than 0: automatic
    var smooth by mutableFloatStateOf(1.5f)
    var speck by mutableFloatStateOf(30f)
    var shown by mutableStateOf(true) // the picture below its outlines
    var measured by mutableStateOf(emptyList<Offset>())
    var outlines by mutableStateOf<Outlines?>(null)
    /** The outlines are not those of the newest changes yet. */
    var tracing by mutableStateOf(false)
    var tracer: Job? = null

    val width get() = bitmap?.width ?: 0
    val height get() = bitmap?.height ?: 0
    val whole get() = Rect(0f, 0f, width.toFloat(), height.toFloat())
    /** What is used of the picture */
    val area get() = edit.crop ?: whole

    fun take(name: String, picture: Bitmap, transparent: Boolean) {
        this.name = name
        original = picture
        bitmap = picture
        edit = Edit(0, null, emptyList(), 100.0 / picture.width)
        before = emptyList()
        after = emptyList()
        tool = Tool.Look
        brush = maxOf(picture.width, picture.height) / 100f
        shape = if (transparent) Shape.Solid else Shape.Dark
        level = -1f
        measured = emptyList()
        outlines = null
    }
    private fun show(e: Edit) {
        if (e.turns != edit.turns) {
            bitmap = original?.let { if (e.turns == 0) it else Bitmap.createBitmap(it, 0, 0, it.width, it.height, Matrix().apply { postRotate(90f * e.turns) }, false) }
            measured = emptyList()
        }
        edit = e
    }
    fun change(e: Edit) { before = (before + edit).takeLast(100); after = emptyList(); show(e) }
    fun undo() { val e = before.lastOrNull() ?: return; before = before.dropLast(1); after = after + edit; show(e) }
    fun redo() { val e = after.lastOrNull() ?: return; after = after.dropLast(1); before = before + edit; show(e) }
    /** A quarter clockwise, with everything on it */
    fun turn() {
        val h = height.toFloat()
        fun to(p: Offset) = Offset(h - p.y, p.x)
        change(edit.copy(turns = (edit.turns + 1) % 4, crop = edit.crop?.let { Rect(h - it.bottom, it.left, h - it.top, it.right) }, strokes = edit.strokes.map { Stroke(it.erase, it.radius, it.at.map(::to)) }))
    }

    fun options() = area.let { doubleArrayOf(shape.ordinal.toDouble(), level.toDouble(), smooth.toDouble(), speck.toDouble(), it.left.toDouble(), it.top.toDouble(), it.right.toDouble(), it.bottom.toDouble()) }
    fun strokes(): FloatArray {
        val all = ArrayList<Float>()
        for (s in edit.strokes) { all += if (s.erase) 1f else 0f; all += s.radius; all += s.at.size.toFloat(); for (p in s.at) { all += p.x; all += p.y } }
        return all.toFloatArray()
    }
    /** The outlines as a file in their real size */
    fun svg(): ByteArray? {
        val o = outlines?.takeIf { it.count > 0 } ?: return null
        val size = String.format(Locale.ROOT, "width=\"%.5fmm\" height=\"%.5fmm\" viewBox=\"0 0 %d %d\"", width * edit.mm, height * edit.mm, width, height)
        return "<svg xmlns=\"http://www.w3.org/2000/svg\" $size>\n${o.svg}</svg>".toByteArray()
    }
    /** Draws a stroke in the place of the picture. */
    fun draw(canvas: Canvas, s: Stroke, clears: Boolean) {
        val p = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 2 * s.radius; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND; color = if (s.erase == (shape == Shape.Light)) 0xFF000000.toInt() else 0xFFFFFFFF.toInt() }
        if (s.erase && clears) p.xfermode = PorterDuffXfermode(PorterDuff.Mode.CLEAR)
        val first = s.at.firstOrNull() ?: return
        canvas.drawPath(Path().apply { moveTo(first.x, first.y); if (s.at.size == 1) lineTo(first.x + 0.01f, first.y) else for (q in s.at.drop(1)) lineTo(q.x, q.y) }, p)
    }
    /** The picture as it was prepared, to lie on a plane */
    fun result(): Bitmap? {
        val from = bitmap ?: return null
        val a = area
        val to = Bitmap.createBitmap(Math.round(a.width).coerceAtLeast(1), Math.round(a.height).coerceAtLeast(1), Bitmap.Config.ARGB_8888)
        val canvas = Canvas(to)
        canvas.translate(-a.left, -a.top)
        canvas.drawBitmap(from, 0f, 0f, null)
        for (s in edit.strokes) draw(canvas, s, shape == Shape.Solid)
        return to
    }

    companion object {
        private const val LONGEST = 1500 // finer than needed, and still quick
        private const val SMALL = 800 // little pictures are enlarged, then their outlines get smooth
        /** Any picture that Android knows, upright. Throws when it is none. */
        fun decode(file: File): Bitmap {
            val picture = ImageDecoder.decodeBitmap(ImageDecoder.createSource(file)) { decoder, info, _ ->
                val long = maxOf(info.size.width, info.size.height)
                val want = if (long > LONGEST) LONGEST else if (long < SMALL) minOf(SMALL, long * 4) else long
                decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
                decoder.setTargetColorSpace(ColorSpace.get(ColorSpace.Named.SRGB))
                decoder.setTargetSize((info.size.width.toLong() * want / long).toInt().coerceAtLeast(2), (info.size.height.toLong() * want / long).toInt().coerceAtLeast(2))
            }
            return if (picture.config == Bitmap.Config.ARGB_8888) picture else picture.copy(Bitmap.Config.ARGB_8888, false) ?: throw java.io.IOException("This picture cannot be used.")
        }
    }
}
