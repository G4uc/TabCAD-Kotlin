package io.github.g4uc.tabcad.kt

import android.graphics.Bitmap

/** The C++ core; see app/src/main/cpp/jni.cpp. */
object Native {
    // What a view call asks for; the same values as View::Change in C++.
    const val REDRAW = 1
    const val PICK = 2
    const val MENU = 4
    const val LATER = 8
    const val SELECTION = 16
    const val HOLDING = 32
    const val DRAWING = 64

    // What an id stands for; a face has none of these.
    const val EDGE_BIT = 0x800000
    const val AREA_BIT = 0x400000
    const val CURVE_BIT = 0x200000
    const val POINT_BIT = 0x100000
    const val PLANE_BIT = 0x080000 // construction planes; their axes are curves

    // What a tap may find, as Pickable in C++
    const val FACES = 1
    const val EDGES = 2
    const val AREAS = 4
    const val CURVES = 8
    const val ALL = 15
    const val POINTS = 32 // corners
    const val PLANES = 64 // construction planes
    const val ORIGIN = 128 // shows the planes through the origin and finds them, too
    private const val ORIGIN_BITS = 0x0F0000
    /** The name of a plane through the origin that was tapped, or null */
    fun originOf(id: Int) = if (id and 0xFFFFFC == ORIGIN_BITS) listOf(null, "p:XY", "p:XZ", "p:YZ")[id and 3] else null
    const val ANYTHING = ALL or PLANES // what a tap finds without a command
    const val USED = 16 // also areas that already became a body

    // Kinds of files for write()
    const val TABCAD = 0
    const val STL = 1
    const val BACKUP = 2
    const val THREE_MF = 3
    const val OBJ = 4
    const val DXF = 5
    const val CSV = 6 // the list of parts

    // history()
    const val GO_TO = 0
    const val UNDO = 1
    const val REDO = 2
    const val DELETE = 3
    const val SUPPRESS = 4
    const val BRING_BACK = 5
    const val SHOW = 6
    const val HIDE = 7
    const val LOOSEN = 8 // an SVG becomes a sketch

    // sketchDo()
    const val SKETCH_UNDO = 0
    const val SKETCH_REDO = 1
    const val SKETCH_DELETE = 2
    const val SKETCH_CONSTRUCTION = 3
    const val SKETCH_ESCAPE = 4
    const val SKETCH_SIDES = 5
    const val SKETCH_RADIUS = 6
    const val SKETCH_GRID = 7
    const val SKETCH_WIDTH = 8
    const val SKETCH_ERASER = 9
    const val SKETCH_JOIN = 10
    const val SKETCH_WAY = 11
    const val SKETCH_SIZES_DONE = 12
    const val SKETCH_BODIES = 13
    const val SKETCH_COPIES = 14
    const val SKETCH_PICK_AXIS = 15
    const val SKETCH_MIRROR = 16

    init { System.loadLibrary("tabcad") }

    // Parts, only from the kernel thread
    external fun newFile(): Long
    external fun open(fd: Int, error: Array<String?>): Long
    external fun free(doc: Long)
    external fun write(doc: Long, fd: Int, kind: Int, quality: Int): Long
    external fun printCheck(doc: Long, quality: Int): DoubleArray
    external fun draw(doc: Long, command: String): String?
    external fun plot(doc: Long, chosen: Boolean, words: Array<String?>): FloatArray
    external fun edgeNear(doc: Long, x: Float, y: Float, reach: Float): FloatArray?
    external fun checksum(fd: Int): Long
    external fun apply(doc: Long, step: Int, spec: String, revision: Int, preview: Boolean): String?
    external fun works(doc: Long, step: Int, spec: String, revision: Int): Boolean
    external fun shellLimits(doc: Long, step: Int): DoubleArray
    /** Shows only what an extrusion adds or takes away, much sooner than apply(), while its arrow is pulled. */
    external fun pulled(doc: Long, step: Int, spec: String, revision: Int): String?
    external fun endPreview(doc: Long)
    external fun edit(doc: Long, step: Int): String?
    external fun endEdit(doc: Long)
    external fun describe(doc: Long, step: Int): String
    external fun history(doc: Long, what: Int, step: Int): String?
    external fun steps(doc: Long): Array<String>
    external fun state(doc: Long): IntArray
    external fun browser(doc: Long): Array<String>
    external fun arrange(doc: Long, command: String): String?
    external fun render(doc: Long, command: String): String?
    /** Joints that move: step, label, the step of the joint that it follows or -1, and for each motion key, name, value, smallest and largest, with tabs. */
    external fun joints(doc: Long): Array<String>
    /** Moves a joint to "turn=30\nslide=5". [reached] gets "Contact" or nothing, then key and value of each motion, with tabs. */
    external fun drive(doc: Long, step: Int, values: String, revision: Int, preview: Boolean, reached: Array<String?>): String?
    /** While the first joint moves by [a], the second one does by [b]; an empty [a] ends it. */
    external fun link(doc: Long, first: Int, second: Int, a: String, b: String): String?
    /** Shows what parts have in common until endPreview(): name, name, mm³ */
    external fun interference(doc: Long): Array<String>
    /** Number, name, how many, mm³ of one, material */
    external fun partsList(doc: Long): Array<String>
    external fun explode(doc: Long, factor: Double)
    external fun studio(doc: Long): FloatArray
    external fun bodiesOf(doc: Long, ids: IntArray): Array<String>
    external fun pull(doc: Long): DoubleArray?
    /** The same of a step that makes a construction plane */
    external fun stepPlane(doc: Long, step: Int): FloatArray?
    external fun facePlane(doc: Long, id: Int, revision: Int): FloatArray?
    external fun measure(doc: Long, ids: IntArray, revision: Int): Array<String>
    external fun parameters(doc: Long): Array<String>
    external fun setParameter(doc: Long, index: Int, name: String, expression: String): String?
    external fun removeParameter(doc: Long, index: Int): String?
    external fun evaluate(doc: Long, expression: String): Double
    external fun setActive(doc: Long, active: Boolean): String?
    /** Reads the bodies of another file for a step of the kind "insert". [beside] gets how far to the right they stand free. */
    external fun offer(doc: Long, fd: Int, name: String, beside: DoubleArray): String?
    /** The same with a picture for the kind "canvas" */
    external fun offerPicture(doc: Long, picture: Bitmap): String?
    /** Reads an SVG file for a new step of the kind "svg"; [size] gets its width and height in mm, and 1 when texts were left out. Returns what is wrong with it. */
    external fun offerSvg(doc: Long, file: ByteArray, name: String, size: DoubleArray): String?
    external fun withdraw(doc: Long)
    external fun isNative(doc: Long): Boolean
    /** About a file of another program: its size, or why it can only be shown */
    external fun note(doc: Long): String
    external fun timelineSaved(doc: Long): Boolean
    external fun scene(doc: Long): Long
    external fun beginSketch(doc: Long, spec: String, revision: Int, error: Array<String?>): Long
    external fun editSketch(doc: Long, step: Int, error: Array<String?>): Long
    external fun project(doc: Long, ids: IntArray, revision: Int, drawing: Array<String?>): String?
    external fun finishSketch(doc: Long, drawing: String): String?
    external fun draft(doc: Long, drawing: String)
    external fun cancelSketch(doc: Long)

    // The 3D view, UI thread
    external fun viewCreate(): Long
    external fun viewShow(view: Long, scene: Long): Int
    external fun viewContentChanged(view: Long): Int
    external fun viewPreviewChanged(view: Long, failed: IntArray): Int
    external fun viewStyle(view: Long, dark: Boolean, body: Boolean, grid: Boolean, endless: Boolean, contrast: Boolean, colors: IntArray): Int
    external fun viewStudio(view: Long, on: Boolean, backdrop: Int, light: Float, bright: Float, floor: Boolean): Int
    external fun viewSection(view: Long, on: Boolean, x: Float, y: Float, z: Float, at: Float): Int
    external fun viewExtent(view: Long, x: Float, y: Float, z: Float, out: FloatArray)
    external fun viewFit(view: Long): Int
    external fun viewZoom(view: Long, factor: Float): Int
    external fun viewOrbit(view: Long, dx: Float, dy: Float): Int
    external fun viewAngles(view: Long, yaw: Float, pitch: Float): Int
    external fun viewClearSelection(view: Long): Int
    external fun viewSelect(view: Long, ids: IntArray, others: IntArray): Int
    external fun viewHand(view: Long, left: Boolean)
    external fun viewPenMode(view: Long, on: Boolean)
    external fun viewPickable(view: Long, kinds: Int, adding: Boolean, boxes: Boolean)
    /** Whether the pen draws a box around what it selects */
    external fun viewBoxing(view: Long): Boolean
    external fun viewTouch(view: Long, action: Int, tool: Int, xy: FloatArray, count: Int, button: Boolean, add: Boolean, contact: Float, ms: Long): Int
    external fun viewHover(view: Long, tool: Int, x: Float, y: Float, inRange: Boolean, button: Boolean, ms: Long): Int
    external fun viewPenSeen(view: Long, ms: Long)
    external fun viewLater(view: Long, ms: Long): Int
    external fun viewLaterDelay(view: Long): Int
    external fun viewHolding(view: Long): Int
    external fun viewSelection(view: Long): IntArray
    external fun viewRevision(view: Long): Int
    external fun viewSee(view: Long, line: DoubleArray, out: FloatArray)
    external fun viewState(view: Long, out: FloatArray)

    // The open sketch, UI thread
    external fun viewOpenSketch(view: Long, sketch: Long, fingerDraws: Boolean): Int
    external fun viewCloseSketch(view: Long): Int
    external fun viewLookAtSketch(view: Long): Int
    external fun viewPicking(view: Long, on: Boolean)
    external fun sketchMarks(view: Long, texts: Array<String?>): FloatArray
    external fun sketchState(view: Long): IntArray
    external fun sketchPossible(view: Long): IntArray
    external fun sketchAreas(view: Long): String
    external fun centreOf(doc: Long, areas: IntArray): Int
    external fun darken(doc: Long): Boolean
    external fun areaIds(doc: Long, step: Int, areas: String): IntArray
    external fun idsOf(doc: Long, entry: String): IntArray
    external fun sketchHint(view: Long): String
    external fun sketchMessage(view: Long): String?
    external fun sketchText(view: Long): String
    external fun sketchReplace(view: Long, drawing: String)
    external fun sketchDimension(view: Long, text: Array<String?>): Int
    external fun sketchSetDimension(view: Long, id: Int, expression: String): String?
    external fun sketchTool(view: Long, tool: Int, rule: Int)
    external fun sketchSizes(view: Long, first: String, second: String): String?
    external fun sketchWords(view: Long): String?
    external fun sketchSetWords(view: Long, text: String, font: String, style: Int, centred: Boolean, height: String, angle: String, outline: FloatArray): String?
    external fun sketchConstrain(view: Long, rule: Int): String?
    external fun sketchDo(view: Long, what: Int, value: Double)

    // Pictures, any thread
    /**
     * The outlines in a picture. [options]: shape, level, smooth, speck, left, top, right, bottom; [strokes]: erase, radius, count, x, y, ...
     * Returns count, x, y, ... for each of them; [svg] gets their shapes and [about] the level, curves, outlines and whether there were too many.
     */
    external fun trace(picture: Bitmap, options: DoubleArray, strokes: FloatArray, svg: Array<String?>, about: DoubleArray): FloatArray?
    /** Enough of the picture is transparent to be its background. */
    external fun transparent(picture: Bitmap): Boolean

    // The 3D view, OpenGL thread
    external fun glCreated(view: Long)
    external fun glResize(view: Long, width: Int, height: Int, density: Float)
    external fun glDraw(view: Long): Int
    external fun glPicture(view: Long, out: Bitmap): Int
    external fun glPick(view: Long): Int
}
