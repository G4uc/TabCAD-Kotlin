package io.github.g4uc.tabcad.kt

import android.animation.ValueAnimator
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.geometry.Offset
import kotlin.math.IEEErem

/** State of the 3D view. The logic is in C++ (render/View.cpp), this carries out what it asks for. UI thread only. */
class Scene3D {
    val handle = Native.viewCreate()
    var surface: SceneView? = null

    var yaw by mutableFloatStateOf(-60f); private set
    var pitch by mutableFloatStateOf(30f); private set
    /** Picked edges and faces; an edge has [Native.EDGE_BIT]. */
    var selected by mutableStateOf(emptyList<Int>()); private set
    /** A finger rests on the glass: taps add and remove items. */
    var holding by mutableStateOf(false); private set
    var menuAt by mutableStateOf<Offset?>(null) // dp in the view, null = closed
    var penInfo by mutableStateOf("")
    var bodyVisible by mutableStateOf(true); private set
    var gridVisible by mutableStateOf(true); private set
    private var dark = false
    private var endless = true
    private var contrast = false

    private val state = FloatArray(8)
    private val handler = Handler(Looper.getMainLooper())
    private val later = Runnable { perform(Native.viewLater(handle, SystemClock.uptimeMillis())) }
    private var turn: ValueAnimator? = null
    private var sized = false

    val selection: String get() {
        val (edges, faces) = selected.partition { it and Native.EDGE_BIT != 0 }
        fun count(n: Int, one: String) = if (n == 1) "1 $one" else "$n ${one}s"
        return when {
            selected.isEmpty() -> "Nothing selected"
            selected.size == 1 -> if (edges.isEmpty()) "Face ${faces[0]}" else "Edge ${edges[0] and Native.EDGE_BIT.inv()}"
            else -> listOfNotNull(count(edges.size, "edge").takeIf { edges.isNotEmpty() }, count(faces.size, "face").takeIf { faces.isNotEmpty() }).joinToString(", ")
        }
    }

    fun perform(change: Int) {
        if (change and Native.LATER != 0) { handler.removeCallbacks(later); handler.postDelayed(later, Native.viewLaterDelay(handle).toLong()) }
        if (change and Native.HOLDING != 0) { holding = Native.viewHolding(handle); trace("holding $holding") }
        if (change and Native.PICK != 0) surface?.pick()
        if (change and Native.SELECTION != 0) { selected = Native.viewSelection(handle).toList(); trace("selection $selection") }
        if (change and (Native.REDRAW or Native.MENU) == 0) return
        Native.viewState(handle, state)
        yaw = state[0]
        pitch = state[1]
        if (change and Native.MENU != 0) menuAt = Offset(state[6], state[7])
        if (change and Native.REDRAW != 0) surface?.requestRender()
        if (debug) surface?.let { v ->
            val at = IntArray(2).also(v::getLocationOnScreen)
            trace("camera ${at[0]} ${at[1]} ${v.width} ${v.height} ${state.take(6).joinToString(" ")}")
        }
    }

    fun show(scene: Long) { turn?.cancel(); perform(Native.viewShow(handle, scene)) }
    fun contentChanged() = perform(Native.viewContentChanged(handle))
    fun previewChanged(failed: List<Int>) { perform(Native.viewPreviewChanged(handle, failed.toIntArray())); trace("failed ${failed.size}") }
    fun fit() { turn?.cancel(); perform(Native.viewFit(handle)) }
    fun zoom(factor: Float) = perform(Native.viewZoom(handle, factor))
    fun orbit(dx: Float, dy: Float) { turn?.cancel(); perform(Native.viewOrbit(handle, dx, dy)) }
    fun clearSelection() = perform(Native.viewClearSelection(handle))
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
    fun openMenu() { surface?.let { val d = it.resources.displayMetrics.density; menuAt = Offset(it.width / d / 2, it.height / d / 2) } }

    fun setStyle(dark: Boolean, endless: Boolean, contrast: Boolean) { this.dark = dark; this.endless = endless; this.contrast = contrast; restyle() }
    fun toggleGrid() { gridVisible = !gridVisible; restyle() }
    fun toggleBody() { clearSelection(); bodyVisible = !bodyVisible; restyle() }
    private fun restyle() = perform(Native.viewStyle(handle, dark, bodyVisible, gridVisible, endless, contrast))
}
