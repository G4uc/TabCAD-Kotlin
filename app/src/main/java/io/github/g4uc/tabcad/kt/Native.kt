package io.github.g4uc.tabcad.kt

/** The C++ core; see app/src/main/cpp/jni.cpp. */
object Native {
    // What a view call asks for; the same values as View::Change in C++.
    const val REDRAW = 1
    const val PICK = 2
    const val MENU = 4
    const val LATER = 8
    const val SELECTION = 16
    const val HOLDING = 32
    const val EDGE_BIT = 0x800000

    const val TABCAD = 0
    const val STL = 1
    const val BACKUP = 2

    init { System.loadLibrary("tabcad") }

    // Parts, only from the kernel thread
    external fun newFile(): Long
    external fun newTestPart(): Long
    external fun open(fd: Int, error: Array<String?>): Long
    external fun free(doc: Long)
    external fun write(doc: Long, fd: Int, kind: Int): Long
    external fun checksum(fd: Int): Long
    external fun fillet(doc: Long, ids: IntArray, revision: Int, radius: Double, preview: Boolean): String?
    external fun filletWorks(doc: Long, ids: IntArray, revision: Int, radius: Double): Boolean
    external fun box(doc: Long, length: Double, width: Double, height: Double, preview: Boolean): String?
    external fun endPreview(doc: Long)
    external fun goTo(doc: Long, step: Int): String?
    external fun setActive(doc: Long, active: Boolean): String?
    external fun labels(doc: Long): Array<String>
    external fun step(doc: Long): Int
    external fun isMesh(doc: Long): Boolean
    external fun isNative(doc: Long): Boolean
    external fun hasBody(doc: Long): Boolean
    external fun timelineSaved(doc: Long): Boolean
    external fun scene(doc: Long): Long

    // The 3D view, UI thread
    external fun viewCreate(): Long
    external fun viewShow(view: Long, scene: Long): Int
    external fun viewContentChanged(view: Long): Int
    external fun viewPreviewChanged(view: Long, failed: IntArray): Int
    external fun viewStyle(view: Long, dark: Boolean, body: Boolean, grid: Boolean, endless: Boolean, contrast: Boolean): Int
    external fun viewFit(view: Long): Int
    external fun viewZoom(view: Long, factor: Float): Int
    external fun viewOrbit(view: Long, dx: Float, dy: Float): Int
    external fun viewAngles(view: Long, yaw: Float, pitch: Float): Int
    external fun viewClearSelection(view: Long): Int
    external fun viewTouch(view: Long, action: Int, tool: Int, xy: FloatArray, count: Int, button: Boolean, add: Boolean, contact: Float, ms: Long): Int
    external fun viewHover(view: Long, tool: Int, x: Float, y: Float, inRange: Boolean, button: Boolean, ms: Long): Int
    external fun viewPenSeen(view: Long, ms: Long)
    external fun viewLater(view: Long, ms: Long): Int
    external fun viewLaterDelay(view: Long): Int
    external fun viewHolding(view: Long): Boolean
    external fun viewSelection(view: Long): IntArray
    external fun viewRevision(view: Long): Int
    external fun viewState(view: Long, out: FloatArray)

    // The 3D view, OpenGL thread
    external fun glCreated(view: Long)
    external fun glResize(view: Long, width: Int, height: Int, density: Float)
    external fun glDraw(view: Long)
    external fun glPick(view: Long): Int
}
