package io.github.g4uc.tabcad.kt

import android.annotation.SuppressLint
import android.content.Context
import android.content.res.Resources
import android.graphics.Bitmap
import android.opengl.GLSurfaceView
import android.os.SystemClock
import android.view.KeyEvent
import android.view.MotionEvent
import android.widget.FrameLayout
import androidx.compose.ui.geometry.Offset
import java.util.concurrent.atomic.AtomicBoolean
import javax.microedition.khronos.egl.EGL10
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.egl.EGLDisplay
import javax.microedition.khronos.opengles.GL10

/** Pixels for one dp of the interface */
fun Resources.scaledDensity() = displayMetrics.density * if (interfaceScale > 0) interfaceScale.coerceIn(Look.SMALLEST, Look.largestScale(configuration)) else Look.usualScale(configuration)

/** The 3D view. Draws only when something changed. */
@SuppressLint("ViewConstructor")
class SceneView(context: Context, private val scene: Scene3D, private val settings: Settings) : GLSurfaceView(context) {
    private val density get() = resources.scaledDensity()
    private val pickQueued = AtomicBoolean()
    private val points = FloatArray(20)
    private val past = FloatArray(2)
    private var frames = 0
    private val again = Runnable { requestRender() }

    init {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(::chooseConfig)
        preserveEGLContextOnPause = true
        setRenderer(object : Renderer {
            override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) = Native.glCreated(scene.handle)
            override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                Native.glResize(scene.handle, width, height, density)
                post(scene::firstSize)
            }
            override fun onDrawFrame(gl: GL10?) {
                val more = Native.glDraw(scene.handle)
                if (more == 1) requestRender() else if (more == 2) { removeCallbacks(again); postDelayed(again, STILL_MS) } // the Render mode gets better while nothing moves
                trace("frames ${++frames}")
            }
        })
        renderMode = RENDERMODE_WHEN_DIRTY
        contentDescription = "3D view"
    }

    /** Smooth edges when the tablet offers them; on its kind of graphics chip they cost almost nothing. */
    private fun chooseConfig(egl: EGL10, display: EGLDisplay): EGLConfig {
        for ((samples, stencil) in listOf(4 to 8, 2 to 8, 0 to 8, 0 to 0)) { // without a stencil a section is only not filled
            val wanted = intArrayOf(
                EGL10.EGL_RED_SIZE, 8, EGL10.EGL_GREEN_SIZE, 8, EGL10.EGL_BLUE_SIZE, 8, EGL10.EGL_DEPTH_SIZE, 24, EGL10.EGL_STENCIL_SIZE, stencil,
                EGL10.EGL_SAMPLES, samples, EGL10.EGL_RENDERABLE_TYPE, 0x40 /* OpenGL ES 3 */, EGL10.EGL_NONE)
            val found = arrayOfNulls<EGLConfig>(1)
            val count = IntArray(1)
            if (egl.eglChooseConfig(display, wanted, found, 1, count) && count[0] > 0) found[0]?.let { return it }
        }
        throw IllegalStateException("This device has no suitable OpenGL ES 3 mode")
    }

    fun pick() {
        if (pickQueued.getAndSet(true)) return
        queueEvent {
            pickQueued.set(false)
            val change = Native.glPick(scene.handle)
            if (change != 0) post { scene.perform(change) }
        }
    }

    /**
     * Draws the finished picture of the Render mode in small parts, so that Android never has to wait for this
     * thread; [done] gets whether it worked.
     */
    fun picture(into: Bitmap, done: (Boolean) -> Unit) {
        var waited = 0
        fun next(): Unit = queueEvent {
            val state = Native.glPicture(scene.handle, into)
            when {
                state == 1 -> post { next() }
                state == 2 -> post { done(true) }
                state == 3 && waited++ < 600 -> postDelayed({ next() }, 500) // the app is in the background
                else -> post { done(false) }
            }
        }
        next()
    }

    private fun tool(e: MotionEvent, index: Int) = when (e.getToolType(index)) {
        MotionEvent.TOOL_TYPE_STYLUS -> 1
        MotionEvent.TOOL_TYPE_ERASER -> 2
        MotionEvent.TOOL_TYPE_MOUSE -> 3
        else -> 0
    }
    private fun button(e: MotionEvent, tool: Int) = if (tool == 1 || tool == 2) Pen.isPressed(e) else e.buttonState and MotionEvent.BUTTON_SECONDARY != 0

    @SuppressLint("ClickableViewAccessibility") // the buttons around the view do the same
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val masked = e.actionMasked
        val leaving = masked == MotionEvent.ACTION_POINTER_UP || masked == MotionEvent.ACTION_UP
        val action = when {
            masked == MotionEvent.ACTION_CANCEL || leaving && e.flags and MotionEvent.FLAG_CANCELED != 0 -> 3
            leaving -> 2
            masked == MotionEvent.ACTION_DOWN || masked == MotionEvent.ACTION_POINTER_DOWN -> 0
            masked == MotionEvent.ACTION_MOVE -> 1
            else -> return true
        }
        if (action == 0) scene.touched()
        val pen = Pen.indexIn(e)
        if (pen < 0 || (0 until e.pointerCount).all { Pen.isPen(e.getToolType(it)) }) send(e, action, leaving, tool(e, e.actionIndex)) { true }
        else { // the pen and fingers in one event: each gets its own part
            val all = masked == MotionEvent.ACTION_MOVE || masked == MotionEvent.ACTION_CANCEL
            val byPen = Pen.isPen(e.getToolType(e.actionIndex))
            if (all || !byPen) send(e, action, leaving, 0) { !Pen.isPen(e.getToolType(it)) }
            if (all || byPen) send(e, action, leaving, tool(e, pen)) { it == pen }
        }
        return true
    }

    private fun send(e: MotionEvent, action: Int, leaving: Boolean, tool: Int, mine: (Int) -> Boolean) {
        var count = 0
        var contact = 0f
        var first = -1
        for (i in 0 until e.pointerCount) {
            if (!mine(i)) continue
            if (first < 0) first = i
            contact = maxOf(contact, e.getTouchMajor(i) / density)
            if (leaving && i == e.actionIndex || count == 10) continue
            points[count * 2] = e.getX(i) / density
            points[count * 2 + 1] = e.getY(i) / density
            ++count
        }
        val byKey = keyPressed && (tool == 1 || tool == 2) && action == 1
        if (byKey || (tool == 1 || tool == 2) && action != 1) keyPressed = false // a press belongs to one stroke only
        val button = button(e, tool) || byKey
        val adds = e.metaState and (KeyEvent.META_CTRL_ON or KeyEvent.META_SHIFT_ON) != 0
        if (tool == 1 || tool == 2) { penTouches = action < 2; penAt = null }
        // The other end of the pen erases what it drew
        if (tool == 2 && action == 0 && scene.rubber == 0.0 && scene.sketch?.tool == Command.Freehand.tool) { turned = true; Native.sketchDo(scene.handle, Native.SKETCH_ERASER, RUBBER) }
        // A hand draws smoother with every point the pen has sent since the last frame
        if (action == 1 && count == 1 && scene.sketch?.tool == Command.Freehand.tool) for (h in 0 until e.historySize) {
            past[0] = e.getHistoricalX(first, h) / density
            past[1] = e.getHistoricalY(first, h) / density
            Native.viewTouch(scene.handle, action, tool, past, 1, button, adds, contact, e.getHistoricalEventTime(h))
        }
        scene.perform(Native.viewTouch(scene.handle, action, tool, points, count, button, adds, contact, e.eventTime))
        if (turned && action >= 2) { turned = false; Native.sketchDo(scene.handle, Native.SKETCH_ERASER, scene.rubber) }
        if (first >= 0) describePen(e, first, tool, if (action >= 2) "up" else "down")
    }

    override fun onHoverEvent(e: MotionEvent): Boolean {
        if (scene.covered) return true
        val tool = tool(e, 0)
        val near = e.actionMasked != MotionEvent.ACTION_HOVER_EXIT
        if (tool == 1 || tool == 2) penAt = if (near) Offset(e.x / density, e.y / density) else null
        // Without a focused view Android takes the first page key for itself, to leave the touch mode
        if (penAt != null && settings.pen?.sendsPageKeys == true && rootView.findFocus() == null) { isFocusableInTouchMode = true; defaultFocusHighlightEnabled = false; requestFocus() }
        scene.perform(Native.viewHover(scene.handle, tool, e.x / density, e.y / density, near, button(e, tool), e.eventTime))
        describePen(e, 0, tool, if (near) "hover" else "away")
        return true
    }

    // Some pens send their button as a key: those of Xiaomi, and with Android 14 those that are connected by Bluetooth.
    private var penAt: Offset? = null // dp, while it hovers here
    private var penTouches = false
    private var keyPressed = false // for the next event of the pen that touches
    private var turned = false
    private var buttonAt = 0L // when the screen itself told of the button
    /** Whether the key is the button of the pen, which then opens the menu like any other one. */
    fun penKey(e: KeyEvent): Boolean {
        val own = e.keyCode in KeyEvent.KEYCODE_STYLUS_BUTTON_PRIMARY..KeyEvent.KEYCODE_STYLUS_BUTTON_TERTIARY
        val page = (e.keyCode == KeyEvent.KEYCODE_PAGE_UP || e.keyCode == KeyEvent.KEYCODE_PAGE_DOWN) && settings.pen?.sendsPageKeys == true && (penAt != null || penTouches)
        if (!own && !page) return false
        if (e.action != KeyEvent.ACTION_DOWN || e.repeatCount > 0) return true
        settings.penHasButton()
        val time = SystemClock.uptimeMillis()
        postDelayed({ // most screens tell of the same press, too
            val at = penAt
            if (time - buttonAt < 300) return@postDelayed
            trace("pen key")
            if (penTouches) keyPressed = true
            else if (at != null && !scene.covered) for (down in listOf(true, false)) scene.perform(Native.viewHover(scene.handle, 1, at.x, at.y, true, down, SystemClock.uptimeMillis()))
        }, 60)
        return true
    }

    override fun onGenericMotionEvent(e: MotionEvent): Boolean {
        if (e.actionMasked != MotionEvent.ACTION_SCROLL) return super.onGenericMotionEvent(e)
        scene.zoom(if (e.getAxisValue(MotionEvent.AXIS_VSCROLL) > 0) 1.2f else 1 / 1.2f)
        return true
    }

    private fun describePen(e: MotionEvent, i: Int, tool: Int, what: String) {
        if (tool != 1 && tool != 2) return
        val button = button(e, tool)
        if (button) buttonAt = SystemClock.uptimeMillis()
        val name = if (tool == 2) "Eraser" else "Pen"
        val tilt = Math.toDegrees(e.getAxisValue(MotionEvent.AXIS_TILT, i).toDouble()).toInt()
        scene.penInfo = if (what == "away" || what == "up") "" else
            "$name $what  pressure ${(e.getPressure(i) * 100).toInt()}%  tilt $tilt°" + if (button) "  button" else ""
        trace("${name.lowercase()} $what button $button")
    }
}

private const val STILL_MS = 150L
private const val RUBBER = 5.0 // mm

/** Holds the 3D view with the controls above it, and sees every pen event first. */
@SuppressLint("ViewConstructor")
class RootView(context: Context, private val scene: Scene3D, private val settings: Settings) : FrameLayout(context) {
    private fun notice(e: MotionEvent) {
        val i = Pen.indexIn(e)
        if (i < 0) return
        settings.penUsed(e, i)
        Native.viewPenSeen(scene.handle, e.eventTime)
    }

    override fun dispatchHoverEvent(e: MotionEvent): Boolean { notice(e); return super.dispatchHoverEvent(e) }

    override fun dispatchTouchEvent(e: MotionEvent): Boolean {
        notice(e)
        val standard = SAMSUNG_BUTTON[e.actionMasked] ?: return super.dispatchTouchEvent(e)
        val copy = MotionEvent.obtain(
            e.downTime, e.eventTime, standard, 1,
            arrayOf(MotionEvent.PointerProperties().also { e.getPointerProperties(0, it) }),
            arrayOf(MotionEvent.PointerCoords().also { e.getPointerCoords(0, it) }),
            e.metaState, e.buttonState or MotionEvent.BUTTON_STYLUS_PRIMARY, e.xPrecision, e.yPrecision,
            e.deviceId, e.edgeFlags, e.source, e.flags)
        return super.dispatchTouchEvent(copy).also { copy.recycle() }
    }

    private companion object {
        /** Samsung tablets use their own action numbers while the button on the S Pen is held. */
        val SAMSUNG_BUTTON = mapOf(211 to MotionEvent.ACTION_DOWN, 212 to MotionEvent.ACTION_UP, 213 to MotionEvent.ACTION_MOVE, 214 to MotionEvent.ACTION_CANCEL)
    }
}
