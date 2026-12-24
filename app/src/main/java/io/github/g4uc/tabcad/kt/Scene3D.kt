package io.github.g4uc.tabcad.kt

import android.animation.ValueAnimator
import android.os.Handler
import android.os.Looper
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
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
    var selected by mutableIntStateOf(0); private set
    var menuAt by mutableStateOf<Offset?>(null) // dp in the view, null = closed
    var penInfo by mutableStateOf("")
    var bodyVisible by mutableStateOf(true); private set
    var gridVisible by mutableStateOf(true); private set
    private var dark = false

    private val state = FloatArray(8)
    private val handler = Handler(Looper.getMainLooper())
    private val longPress = Runnable { perform(Native.viewLongPress(handle)) }
    private var turn: ValueAnimator? = null
    private var sized = false

    val edgeSelected get() = selected and Native.EDGE_BIT != 0
    val selection get() = when {
        selected == 0 -> "Nothing selected"
        edgeSelected -> "Edge ${selected and Native.EDGE_BIT.inv()}"
        else -> "Face $selected"
    }

    fun perform(change: Int) {
        if (change and Native.STOP_LONG_PRESS != 0) handler.removeCallbacks(longPress)
        if (change and Native.START_LONG_PRESS != 0) handler.postDelayed(longPress, 500)
        if (change and Native.PICK != 0) surface?.pick()
        if (change and Native.SELECTION != 0) { selected = Native.viewSelected(handle); trace("selection $selection") }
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

    fun setDark(value: Boolean) { dark = value; restyle() }
    fun toggleGrid() { gridVisible = !gridVisible; restyle() }
    fun toggleBody() { clearSelection(); bodyVisible = !bodyVisible; restyle() }
    private fun restyle() = perform(Native.viewStyle(handle, dark, bodyVisible, gridVisible))
}
