package io.github.g4uc.tabcad.kt

import android.annotation.SuppressLint
import android.content.Context
import android.content.res.Resources
import android.opengl.GLSurfaceView
import android.view.KeyEvent
import android.view.MotionEvent
import android.widget.FrameLayout
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicBoolean
import javax.microedition.khronos.egl.EGL10
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.egl.EGLDisplay
import javax.microedition.khronos.opengles.GL10

/** Pixels for one dp. Phones and small tablets get everything a little smaller, so that the part keeps enough room. */
fun Resources.scaledDensity() = displayMetrics.density * (configuration.smallestScreenWidthDp / 640f).coerceIn(0.75f, 1f)

/** The 3D view. Draws only when something changed. */
@SuppressLint("ViewConstructor")
class SceneView(context: Context, private val scene: Scene3D) : GLSurfaceView(context) {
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
     * thread; [done] gets RGBA rows from the top, or null.
     */
    fun picture(width: Int, height: Int, done: (ByteBuffer?) -> Unit) {
        val pixels = runCatching { ByteBuffer.allocateDirect(width * height * 4) }.getOrNull() ?: return done(null)
        var waited = 0
        fun next(): Unit = queueEvent {
            val state = Native.glPicture(scene.handle, width, height, pixels)
            when {
                state == 1 -> post { next() }
                state == 2 -> post { done(pixels) }
                state == 3 && waited++ < 600 -> postDelayed({ next() }, 500) // the app is in the background
                else -> post { done(null) }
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
    private fun button(e: MotionEvent) = e.buttonState and
        (MotionEvent.BUTTON_STYLUS_PRIMARY or MotionEvent.BUTTON_STYLUS_SECONDARY or MotionEvent.BUTTON_SECONDARY) != 0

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
        var count = 0
        var contact = 0f
        for (i in 0 until e.pointerCount) {
            contact = maxOf(contact, e.getTouchMajor(i) / density)
            if (leaving && i == e.actionIndex || count == 10) continue
            points[count * 2] = e.getX(i) / density
            points[count * 2 + 1] = e.getY(i) / density
            ++count
        }
        val tool = tool(e, e.actionIndex)
        val adds = e.metaState and (KeyEvent.META_CTRL_ON or KeyEvent.META_SHIFT_ON) != 0
        if (action == 0) scene.touched()
        // A hand draws smoother with every point the pen has sent since the last frame
        if (action == 1 && e.pointerCount == 1 && scene.sketch?.tool == Command.Freehand.tool) for (h in 0 until e.historySize) {
            past[0] = e.getHistoricalX(h) / density
            past[1] = e.getHistoricalY(h) / density
            Native.viewTouch(scene.handle, action, tool, past, 1, button(e), adds, contact, e.getHistoricalEventTime(h))
        }
        scene.perform(Native.viewTouch(scene.handle, action, tool, points, count, button(e), adds, contact, e.eventTime))
        describePen(e, tool, if (action >= 2) "up" else "down")
        return true
    }

    override fun onHoverEvent(e: MotionEvent): Boolean {
        if (scene.covered) return true
        val tool = tool(e, 0)
        val near = e.actionMasked != MotionEvent.ACTION_HOVER_EXIT
        scene.perform(Native.viewHover(scene.handle, tool, e.x / density, e.y / density, near, button(e), e.eventTime))
        describePen(e, tool, if (near) "hover" else "away")
        return true
    }

    override fun onGenericMotionEvent(e: MotionEvent): Boolean {
        if (e.actionMasked != MotionEvent.ACTION_SCROLL) return super.onGenericMotionEvent(e)
        scene.zoom(if (e.getAxisValue(MotionEvent.AXIS_VSCROLL) > 0) 1.2f else 1 / 1.2f)
        return true
    }

    private fun describePen(e: MotionEvent, tool: Int, what: String) {
        if (tool != 1 && tool != 2) return
        val name = if (tool == 2) "Eraser" else "Pen"
        val tilt = Math.toDegrees(e.getAxisValue(MotionEvent.AXIS_TILT).toDouble()).toInt()
        scene.penInfo = if (what == "away" || what == "up") "" else
            "$name $what  pressure ${(e.pressure * 100).toInt()}%  tilt $tilt°" + if (button(e)) "  button" else ""
        trace("pen $what button ${button(e)}")
    }
}

private const val STILL_MS = 150L

/** Holds the 3D view with the controls above it, and sees every pen event first. */
@SuppressLint("ViewConstructor")
class RootView(context: Context, private val scene: Scene3D) : FrameLayout(context) {
    private fun notice(e: MotionEvent) {
        val type = e.getToolType(0)
        if (type == MotionEvent.TOOL_TYPE_STYLUS || type == MotionEvent.TOOL_TYPE_ERASER) Native.viewPenSeen(scene.handle, e.eventTime)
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
