package io.github.g4uc.tabcad.kt

import android.animation.ValueAnimator
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.geometry.Offset
import kotlin.math.IEEErem
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

/** The open sketch as the toolbar sees it; the numbers come from sketchState() in jni.cpp. */
class SketchState(private val n: IntArray) {
    val tool get() = n[0]
    val rule get() = n[1]
    val selected get() = n[2]
    val freedoms get() = n[3]
    val areas get() = n[4]
    val canUndo get() = n[5] != 0
    val canRedo get() = n[6] != 0
    val construction get() = n[7] != 0
    val version get() = n[8]
    val items get() = n[9]
    /** Points of the shape that is being drawn */
    val placed get() = n[10]
    val news get() = n[11] != 0
    val selection get() = n[12]
    val pickedAreas get() = n[13]
    /** The id of the text that is selected, or 0 */
    val text get() = n[14]
    fun same(other: IntArray) = n.contentEquals(other)
}
/**
 * Section Analysis: a cut across [x], [y], [z], along which the part reaches from [low] to [high]. What is taken away
 * is the part in [front] of the place [at], or the one behind it.
 */
data class Section(val plane: String, val x: Float, val y: Float, val z: Float, val low: Float, val high: Float, val at: Float, val front: Boolean) {
    /** How much is taken away: from the front, or with a minus from the other side; 0 leaves the part whole. */
    val depth get() = if (front) high - at else low - at
    val size get() = high - low
    fun deep(depth: Float) = if (depth >= 0) copy(at = high - depth, front = true) else copy(at = low - depth, front = false)
    fun flipped() = copy(front = !front)
}

/** A dimension waits for its size. */
class Asking(val id: Int, val text: String)

/** State of the 3D view. The logic is in C++ (render/View.cpp), this carries out what it asks for. UI thread only. */
class Scene3D {
    val handle = Native.viewCreate()
    var surface: SceneView? = null

    var yaw by mutableFloatStateOf(-60f); private set
    var pitch by mutableFloatStateOf(30f); private set
    /** Picked items; see the bits in [Native]. */
    var selected by mutableStateOf(emptyList<Int>()); private set
    /** Called when the user picked something else. */
    var onSelect: (List<Int>) -> Unit = {}
    /** A finger rests on the glass: taps add and remove items. */
    var holding by mutableStateOf(false); private set
    /** The same, but Android does not tell any more whether the finger is still there. */
    var assumed = false; private set
    var onHolding: () -> Unit = {}
    /** Something else stands in front of the view: the pen above it means nothing. */
    var covered = false
    var menuAt by mutableStateOf<Offset?>(null) // dp in the view, null = closed
    var penInfo by mutableStateOf("")
    /** Changes with every new picture while [watched], for what is drawn over the part. */
    var frame by mutableIntStateOf(0); private set
    var watched = false
    var bodyVisible by mutableStateOf(true); private set
    var gridVisible by mutableStateOf(true); private set

    var sketch by mutableStateOf<SketchState?>(null); private set
    /** Changes with everything that is drawn over the view. */
    var drawing by mutableIntStateOf(0); private set
    var hint by mutableStateOf(""); private set
    /** Constraints that fit the selected items. */
    var possible by mutableStateOf(emptySet<Int>()); private set
    var asking by mutableStateOf<Asking?>(null)
    /** Taps take edges of the body into the sketch. */
    var projecting by mutableStateOf(false); private set
    /** Bodies are out of the way while a sketch is open, unless somebody wants to see them. */
    var bodiesInSketch by mutableStateOf(false); private set
    /** The drawing changed, or the editor has something to say. */
    var onSketch: (changed: Boolean, message: String?) -> Unit = { _, _ -> }

    private var dark = false
    private var endless = true
    private var contrast = false

    private val state = FloatArray(8)
    private val handler = Handler(Looper.getMainLooper())
    private val later = Runnable { perform(Native.viewLater(handle, SystemClock.uptimeMillis())) }
    private var turn: ValueAnimator? = null
    private var sized = false
    private var sketchOpen = false

    val selection: String get() = sketch?.let { s ->
        when {
            s.selected > 0 -> if (s.selected == 1) "1 item" else "${s.selected} items"
            s.text != 0 -> "Text"
            s.items == 0 -> "Empty sketch"
            s.freedoms == 0 -> "Fully constrained"
            else -> "Under-constrained: ${s.freedoms}"
        }
    } ?: describe(selected)

    /** The pen draws a box around what it selects */
    var boxing by mutableStateOf(false)
        private set
    fun perform(change: Int) {
        if (change and Native.LATER != 0) { handler.removeCallbacks(later); handler.postDelayed(later, Native.viewLaterDelay(handle).toLong()) }
        if (change and Native.HOLDING != 0) { Native.viewHolding(handle).let { holding = it != 0; assumed = it == 2 }; trace("holding $holding"); onHolding() }
        if (change and Native.PICK != 0) surface?.pick()
        if (change and Native.SELECTION != 0) {
            selected = Native.viewSelection(handle).toList()
            trace("selection ${describe(selected)}")
            onSelect(selected)
        }
        if (change and Native.DRAWING != 0) {
            updateSketch()
            val now = Native.viewBoxing(handle)
            if (now || boxing) ++drawing
            boxing = now
        }
        if (change and (Native.REDRAW or Native.MENU) == 0) return
        Native.viewState(handle, state)
        yaw = state[0]
        pitch = state[1]
        if (change and Native.MENU != 0) menuAt = Offset(state[6], state[7])
        if (change and Native.REDRAW != 0) { surface?.requestRender(); if (watched) ++frame }
        if (debug) surface?.let { v ->
            val at = IntArray(2).also(v::getLocationOnScreen)
            trace("camera ${at[0]} ${at[1]} ${v.width} ${v.height} ${state.take(6).joinToString(" ")}")
        }
    }

    fun show(scene: Long) { turn?.cancel(); perform(Native.viewShow(handle, scene)) }
    fun contentChanged() = perform(Native.viewContentChanged(handle))
    fun previewChanged(failed: List<Int>) { perform(Native.viewPreviewChanged(handle, failed.toIntArray())); trace("failed ${failed.size}") }
    fun fit() { turn?.cancel(); if (sketch != null) lookAtSketch() else perform(Native.viewFit(handle)) }
    fun zoom(factor: Float) = perform(Native.viewZoom(handle, factor))
    fun orbit(dx: Float, dy: Float) { turn?.cancel(); perform(Native.viewOrbit(handle, dx, dy)) }
    fun clearSelection() = perform(Native.viewClearSelection(handle))
    fun select(ids: List<Int>, others: List<Int> = emptyList()) = perform(Native.viewSelect(handle, ids.toIntArray(), others.toIntArray()))
    /** A command that takes areas may take one a second time. With [boxes] the pen selects all that is in the box it draws. */
    fun pickable(kinds: Int, adding: Boolean = false, boxes: Boolean = adding) = Native.viewPickable(handle, if (kinds != Native.ANYTHING && kinds and Native.AREAS != 0) kinds or Native.USED else kinds, adding, boxes)
    /** Then only the pen selects lines, and a finger faces and areas */
    fun setPenMode(on: Boolean) = Native.viewPenMode(handle, on)
    fun setLeftHanded(left: Boolean) = Native.viewHand(handle, left)
    fun touched() { turn?.cancel() }
    fun firstSize() { if (!sized) { sized = true; fit() } }

    fun turnTo(toYaw: Float, toPitch: Float) {
        turn?.cancel()
        val fromYaw = yaw
        val fromPitch = pitch
        val delta = (toYaw - fromYaw).IEEErem(360f) // the shorter way round
        turn = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = 260
            addUpdateListener {
                val t = it.animatedValue as Float
                perform(Native.viewAngles(handle, fromYaw + delta * t, fromPitch + (toPitch - fromPitch) * t))
            }
            start()
        }
    }

    /** Opens the marking menu in the middle, for those who have no pen button. */
    fun openMenu() { surface?.let { val d = it.resources.scaledDensity(); menuAt = Offset(it.width / d / 2, it.height / d / 2) } }

    fun setStyle(dark: Boolean, endless: Boolean, contrast: Boolean) { this.dark = dark; this.endless = endless; this.contrast = contrast; restyle() }
    fun toggleGrid() { gridVisible = !gridVisible; restyle() }
    fun toggleBody() { clearSelection(); bodyVisible = !bodyVisible; restyle() }
    private fun restyle() = perform(Native.viewStyle(handle, dark, bodyVisible, gridVisible, endless, contrast))

    /** The Render mode, or null for the usual view */
    fun setStudio(s: Studio?) {
        perform(Native.viewStudio(handle, s != null, s?.backdrop ?: 0, s?.light ?: 0f, s?.bright ?: 1f, s?.floor ?: true))
        trace("studio ${if (s == null) "off" else "${s.backdrop} ${s.light} ${s.bright} ${s.floor}"}")
    }
    fun redraw() = perform(Native.REDRAW)

    fun setSection(s: Section?) {
        val side = if (s?.front == false) -1 else 1
        perform(if (s == null) Native.viewSection(handle, false, 0f, 0f, 1f, 0f) else Native.viewSection(handle, true, s.x * side, s.y * side, s.z * side, s.at * side))
        trace("section ${if (s == null) "off" else "${s.plane} ${Format.number(s.depth.toDouble())} of ${Format.number(s.size.toDouble())}"}")
    }
    /** From where to where the part reaches in this direction */
    fun reach(x: Float, y: Float, z: Float): ClosedFloatingPointRange<Float> {
        val ends = FloatArray(2)
        Native.viewExtent(handle, x, y, z, ends)
        return ends[0]..maxOf(ends[0], ends[1])
    }
    /** Turns the view when the cut could not be seen from here. */
    fun faceCut(s: Section) {
        val side = if (s.front) 1 else -1
        val n = floatArrayOf(s.x * side, s.y * side, s.z * side)
        val e = towardsEye()
        val towards = n[0] * e[0] + n[1] * e[1] + n[2] * e[2]
        if (towards > 0.08f) return
        for (i in 0..2) e[i] += n[i] * (if (towards > -0.4f) 0.5f - 2 * towards else -2 * towards) // as in a mirror
        val flat = hypot(e[0], e[1])
        turnTo(if (flat < 1e-3f) yaw else Math.toDegrees(atan2(e[1].toDouble(), e[0].toDouble())).toFloat(), Math.toDegrees(atan2(e[2].toDouble(), flat.toDouble())).toFloat())
    }
    /** From the part towards the eye */
    fun towardsEye(): FloatArray {
        val y = Math.toRadians(yaw.toDouble())
        val p = Math.toRadians(pitch.toDouble())
        return floatArrayOf((cos(p) * cos(y)).toFloat(), (cos(p) * sin(y)).toFloat(), sin(p).toFloat())
    }

    // ---- sketch ------------------------------------------------------------------

    /** The SVG file that is placed next */
    var svg by mutableStateOf("")
    fun openSketch(sketch: Long, fingerDraws: Boolean) {
        svg = ""
        turn?.cancel()
        menuAt = null
        this.sketch = null
        sketchOpen = true
        bodiesInSketch = false
        perform(Native.viewOpenSketch(handle, sketch, fingerDraws))
    }
    fun closeSketch() {
        project(false)
        sketchOpen = false
        sketch = null
        asking = null
        hint = ""
        possible = emptySet()
        perform(Native.viewCloseSketch(handle))
        ++drawing
    }
    fun showBodies(on: Boolean) {
        bodiesInSketch = on
        sketchDo(Native.SKETCH_BODIES, if (on) 1.0 else 0.0)
        redraw()
        trace("bodies in the sketch $on")
    }
    fun lookAtSketch() { turn?.cancel(); perform(Native.viewLookAtSketch(handle)) }
    fun drawingText() = Native.sketchText(handle)
    fun replaceDrawing(text: String) { Native.sketchReplace(handle, text); updateSketch() }
    fun useTool(tool: Int) { project(false); Native.sketchTool(handle, tool, 0); updateSketch() }
    fun constrain(rule: Int): String? { project(false); return Native.sketchConstrain(handle, rule).also { updateSketch() } }
    fun sketchDo(what: Int, value: Double = 0.0) { Native.sketchDo(handle, what, value); updateSketch() }
    /** Sizes that the next shapes get; an empty one is left to the pen. */
    fun setSizes(first: String, second: String): String? = Native.sketchSizes(handle, first, second).also { updateSketch() }
    /** The next picture that is placed: its name and size. Returns what is wrong with the file. */
    fun openSvg(name: String, file: ByteArray): String? {
        if (!sketchOpen) return null
        val size = DoubleArray(2)
        val error = Native.sketchSvg(handle, file, size)
        if (error == null) { svg = "$name, ${Format.number(size[0])} x ${Format.number(size[1])} mm"; useTool(Command.ImportSvg.tool) }
        trace("svg ${file.size}: ${error ?: svg}")
        return error
    }
    fun words(): Words? = Native.sketchWords(handle)?.split('\n', limit = 6)?.let { Words(it[5], it[0], it[1].toInt(), it[2] == "1", it[3], it[4]) }
    /** Changes the selected text, or the one that is drawn next. */
    fun setWords(w: Words): String? {
        if (w.text.isBlank()) return null
        val outline = Letters.outline(w.text, w.font, w.style)
        // Without its font a text keeps its letters, and only its size and place can change.
        if (outline == null && words()?.let { it.text == w.text && it.font == w.font && it.style == w.style } != true) return "The font ${Letters.name(w.font)} is not on this device. Choose another one, or add it."
        val error = Native.sketchSetWords(handle, w.text, w.font, w.style, w.centred, w.height, w.angle, outline ?: FloatArray(0))
        updateSketch()
        trace("text ${w.text.length} ${w.font} ${w.style} ${w.height} ${w.angle}: ${error ?: "fine"}")
        return error
    }
    fun setDimension(text: String): String? {
        val id = asking?.id ?: return null
        val error = Native.sketchSetDimension(handle, id, text)
        if (error == null) asking = null
        updateSketch()
        return error
    }
    fun project(on: Boolean) {
        if (projecting == on) return
        projecting = on
        if (on) { Native.sketchTool(handle, 0, 0); updateSketch() }
        hint = if (on) "Tap edges of the body" else Native.sketchHint(handle)
        Native.viewPicking(handle, on)
        redraw() // the bodies come and go
        pickable(if (on) Native.EDGES else Native.ANYTHING, boxes = true)
        select(emptyList())
    }
    private fun updateSketch() {
        if (!sketchOpen) return
        ++drawing
        hint = if (projecting) "Tap edges of the body" else Native.sketchHint(handle)
        val now = Native.sketchState(handle)
        val before = sketch
        if (before?.same(now) == true) return
        val s = SketchState(now)
        sketch = s
        if (before == null || s.version != before.version || s.selection != before.selection) possible = Native.sketchPossible(handle).toSet()
        val message = if (s.news) Native.sketchMessage(handle) else null
        if (s.news) {
            val text = arrayOfNulls<String>(1)
            val id = Native.sketchDimension(handle, text)
            if (id != 0) asking = Asking(id, text[0].orEmpty())
        }
        onSketch(before != null && s.version != before.version, message)
        trace("sketch tool ${s.tool} items ${s.items} areas ${s.areas} freedoms ${s.freedoms} selected ${s.selected} picked ${s.pickedAreas} text ${s.text}")
    }

    companion object {
        private const val ABOVE = Native.EDGE_BIT or Native.AREA_BIT or Native.CURVE_BIT or Native.POINT_BIT or Native.PLANE_BIT
        fun describe(ids: List<Int>): String {
            if (ids.isEmpty()) return "Nothing selected"
            val kinds = listOf(
                "edge" to ids.count { it and Native.EDGE_BIT != 0 },
                "area" to ids.count { it and Native.AREA_BIT != 0 },
                "curve" to ids.count { it and Native.CURVE_BIT != 0 },
                "point" to ids.count { it and Native.POINT_BIT != 0 },
                "plane" to ids.count { it and ABOVE == Native.PLANE_BIT },
                "face" to ids.count { it and ABOVE == 0 })
            if (ids.size == 1) return kinds.first { it.second == 1 }.first.replaceFirstChar(Char::uppercase) + " ${ids[0] and 0x7FFFF}"
            return kinds.filter { it.second > 0 }.joinToString(", ") { (name, n) -> if (n == 1) "1 $name" else "$n ${name}s" }
        }
    }
}
