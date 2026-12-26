package io.github.g4uc.tabcad.kt

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/** A field of a command that takes items from the 3D view, or one of the [fixed] names. */
class Role(val key: String, val label: String, val prompt: String, val kinds: Int, val fixed: List<Pair<String, String>> = emptyList(), val adds: Boolean = false, val optional: Boolean = false)

/** A field with a value. [shown] looks at the other values. */
sealed class Field(val key: String, val label: String, val first: String, val shown: (Map<String, String>) -> Boolean)
class Size(key: String, label: String, first: String, val step: Double, val unit: String = "mm", val flips: Boolean = false, val zero: Boolean = false, shown: (Map<String, String>) -> Boolean = { true }) : Field(key, label, first, shown)
class Choice(key: String, label: String, val options: List<Pair<String, String>>, shown: (Map<String, String>) -> Boolean = { true }) : Field(key, label, options[0].first, shown) {
    /** The names of the options, which can say more when the other values are known. */
    fun named(values: Map<String, String>): List<Pair<String, String>> {
        if (key != "pitch") return options
        val (usual, fine) = PITCH_OF[values["size"]] ?: return options
        return listOf("0" to "Standard, ${Format.number(usual)} mm", "fine" to "Fine, ${Format.number(fine)} mm") + options.drop(2)
    }
}

private val PLANES = listOf("p:XY" to "XY", "p:XZ" to "XZ", "p:YZ" to "YZ")
private val AXES = listOf("a:X" to "X", "a:Y" to "Y", "a:Z" to "Z")
private val PROFILE = Role("profile", "Profile", "Select an area or flat face", Native.AREAS or Native.FACES)
private val JOINING = listOf("join" to "Join", "cut" to "Cut", "intersect" to "Intersect", "new" to "New Body")
private val BODIES = Role("body", "Bodies", "Tap a body", Native.FACES)
private val PLANE = Role("plane", "Plane", "A plane, flat face or line", Native.FACES or Native.CURVES or Native.PLANES, PLANES)
private fun flat(key: String, label: String, prompt: String = "A plane or flat face", optional: Boolean = false) = Role(key, label, prompt, Native.FACES or Native.PLANES, PLANES, optional = optional)
private val STRAIGHT = Native.ALL and Native.AREAS.inv() // edges and lines; a round face stands for its axis
private val COPIES = Choice("operation", "Operation", listOf("new" to "New Body", "join" to "Join"))
private val THREADS = listOf("0" to "Automatic") + listOf("2", "2.5", "3", "4", "5", "6", "8", "10", "12", "14", "16", "18", "20", "24", "30", "36").map { it to "M$it" }
private val PITCHES = listOf("0" to "Standard", "fine" to "Fine", "turns" to "Number of Turns", "own" to "Own Pitch")
/** Millimetres from one turn to the next: standard and fine. The same as in core/model/Thread.cpp */
private val PITCH_OF = mapOf("2" to (0.4 to 0.25), "2.5" to (0.45 to 0.35), "3" to (0.5 to 0.35), "4" to (0.7 to 0.5), "5" to (0.8 to 0.5), "6" to (1.0 to 0.75), "8" to (1.25 to 1.0), "10" to (1.5 to 1.25), "12" to (1.75 to 1.25),
    "14" to (2.0 to 1.5), "16" to (2.0 to 1.5), "18" to (2.5 to 1.5), "20" to (2.5 to 1.5), "24" to (3.0 to 2.0), "30" to (3.5 to 2.0), "36" to (4.0 to 3.0))
private val JOINTS = listOf("rigid" to "Rigid", "revolute" to "Revolute", "slider" to "Slider", "cylindrical" to "Cylindrical", "pinslot" to "Pin-Slot", "planar" to "Planar", "ball" to "Ball")
private fun moves(vararg types: String): (Map<String, String>) -> Boolean = { it["type"] in types }
private fun limited(vararg types: String): (Map<String, String>) -> Boolean = { it["limits"] == "1" && it["type"] in types }
/** How far a joint is moved, and between which limits. The keys are those of movesOf() in core/model/Assembly.cpp */
private val MOTION = listOf(
    Size("turn", "Rotate", "0", 15.0, "°", flips = true, shown = moves("revolute", "cylindrical", "pinslot", "planar", "ball")),
    Size("slide", "Slide", "0", 1.0, flips = true, shown = moves("slider", "cylindrical", "pinslot", "planar")),
    Size("slide2", "Slide 2", "0", 1.0, flips = true, shown = moves("planar")),
    Size("turnx", "Tilt X", "0", 15.0, "°", flips = true, shown = moves("ball")),
    Size("turny", "Tilt Y", "0", 15.0, "°", flips = true, shown = moves("ball")),
    Size("way", "Slide Way", "0", 15.0, "°", flips = true, shown = moves("pinslot", "planar")),
    Choice("limits", "Limits", listOf("0" to "None", "1" to "Set Limits"), shown = { it["type"] != "rigid" }),
    Size("turnlow", "Rotate Min", "-90", 15.0, "°", flips = true, shown = limited("revolute", "cylindrical", "pinslot", "planar", "ball")),
    Size("turnhigh", "Rotate Max", "90", 15.0, "°", flips = true, shown = limited("revolute", "cylindrical", "pinslot", "planar", "ball")),
    Size("slidelow", "Slide Min", "0", 1.0, flips = true, shown = limited("slider", "cylindrical", "pinslot", "planar")),
    Size("slidehigh", "Slide Max", "50", 1.0, flips = true, shown = limited("slider", "cylindrical", "pinslot", "planar")),
    Size("slide2low", "Slide 2 Min", "0", 1.0, flips = true, shown = limited("planar")),
    Size("slide2high", "Slide 2 Max", "50", 1.0, flips = true, shown = limited("planar")),
    Size("tilt", "Tilt Max", "45", 5.0, "°", shown = limited("ball")))
private val OPERATION = Choice("operation", "Operation", JOINING)

/** The steps of the timeline that have a window. Keys and values are those of Document::apply() in C++. */
enum class Kind(val id: String, val title: String, val glyph: String, val roles: List<Role>, val fields: List<Field>, val limit: String? = null) {
    Sketch("sketch", "Sketch", "sketch",
        listOf(flat("plane", "Plane", "Select a plane or flat face")),
        listOf(Size("offset", "Offset", "0", 1.0, flips = true))),
    Extrude("extrude", "Extrude", "extrude", listOf(PROFILE), listOf(
        Choice("extent", "Extent", listOf("distance" to "Distance", "all" to "All")),
        Choice("direction", "Direction", listOf("one" to "One Side", "two" to "Two Sides", "symmetric" to "Symmetric")),
        Size("distance", "Distance", "10", 1.0, flips = true) { it["extent"] != "all" },
        Size("distance2", "Side 2", "10", 1.0, flips = true) { it["extent"] != "all" && it["direction"] == "two" },
        Size("taper", "Taper Angle", "0", 1.0, "°", flips = true) { it["extent"] != "all" },
        Choice("operation", "Operation", listOf("auto" to "Automatic") + JOINING)), "taper"),
    Revolve("revolve", "Revolve", "revolve",
        listOf(PROFILE, Role("axis", "Axis", "Select a line or round face", Native.ALL and Native.AREAS.inv(), AXES)), listOf(
        Size("angle", "Angle", "360", 15.0, "°", flips = true),
        Choice("direction", "Direction", listOf("one" to "One Side", "symmetric" to "Symmetric")),
        OPERATION)),
    Sweep("sweep", "Sweep", "sweep",
        listOf(PROFILE, Role("path", "Path", "Select lines, arcs or edges", Native.CURVES or Native.EDGES)), listOf(
        Choice("chain", "Path", listOf("1" to "Connected Curves", "0" to "Selected Only")),
        OPERATION)),
    Loft("loft", "Loft", "loft",
        listOf(Role("profile", "Sections", "Select areas or faces in order", Native.AREAS or Native.FACES, adds = true)), listOf(
        Choice("ruled", "Sides", listOf("0" to "Smooth", "1" to "Straight")),
        OPERATION)),
    Box("box", "Box", "block", emptyList(), listOf(Size("length", "Length", "60", 5.0), Size("width", "Width", "40", 5.0), Size("height", "Height", "20", 5.0))),
    Fillet("fillet", "Fillet", "fillet", listOf(Role("edge", "Edges", "Select edges or faces", Native.EDGES or Native.FACES)), listOf(Size("radius", "Radius", "2", 0.5)), "radius"),
    Chamfer("chamfer", "Chamfer", "chamfer", listOf(Role("edge", "Edges", "Select edges or faces", Native.EDGES or Native.FACES)), listOf(Size("distance", "Distance", "2", 0.5)), "distance"),
    Shell("shell", "Shell", "shell", listOf(Role("face", "Open Faces", "Select faces to open", Native.FACES)), listOf(Size("thickness", "Thickness", "2", 0.5)), "thickness"),
    Move("move", "Move/Copy", "move", listOf(Role("body", "Bodies", "Tap a body", Native.FACES)), listOf(
        Size("x", "X Distance", "0", 1.0, flips = true),
        Size("y", "Y Distance", "0", 1.0, flips = true),
        Size("z", "Z Distance", "0", 1.0, flips = true),
        Size("turnx", "X Angle", "0", 15.0, "°", flips = true),
        Size("turny", "Y Angle", "0", 15.0, "°", flips = true),
        Size("turnz", "Z Angle", "0", 15.0, "°", flips = true),
        Choice("copy", "Result", listOf("0" to "Move", "1" to "Create Copy")))),
    Insert("insert", "Insert Part", "insert", emptyList(), listOf(
        Size("x", "X Distance", "0", 1.0, flips = true),
        Size("y", "Y Distance", "0", 1.0, flips = true),
        Size("z", "Z Distance", "0", 1.0, flips = true),
        Size("turnx", "X Angle", "0", 15.0, "°", flips = true),
        Size("turny", "Y Angle", "0", 15.0, "°", flips = true),
        Size("turnz", "Z Angle", "0", 15.0, "°", flips = true))),
    Align("align", "Align", "align", listOf(
        Role("from", "Moves", "On the part that moves", Native.FACES or Native.EDGES),
        Role("to", "Goes To", "Where it should go", Native.FACES or Native.EDGES or Native.PLANES or Native.CURVES, PLANES)), listOf(
        Choice("fit", "Position", listOf("centre" to "Centers Meet", "touch" to "Only Touch")),
        Choice("flip", "Side", listOf("0" to "Facing", "1" to "Turned Over")),
        Size("offset", "Offset", "0", 1.0, flips = true),
        Size("angle", "Angle", "0", 15.0, "°", flips = true))),
    Thread("thread", "Thread", "thread", listOf(Role("face", "Face", "Select a round face", Native.FACES)), listOf(
        Choice("size", "Size", THREADS),
        Choice("pitch", "Pitch", PITCHES),
        Size("turns", "Turns", "10", 1.0, "") { it["pitch"] == "turns" },
        Size("rise", "Own Pitch", "2", 0.25) { it["pitch"] == "own" },
        Choice("groove", "Groove", listOf("0" to "Standard", "own" to "Own Width")),
        Size("groovewidth", "Width", "1", 0.1) { it["groove"] == "own" },
        Choice("hand", "Direction", listOf("right" to "Right Hand", "left" to "Left Hand")),
        Choice("extent", "Extent", listOf("all" to "Full Length", "part" to "Length")),
        Size("length", "Length", "10", 1.0) { it["extent"] == "part" },
        Size("offset", "Offset", "0", 1.0, zero = true) { it["extent"] == "part" },
        Choice("start", "Start", listOf("0" to "First End", "1" to "Other End")) { it["extent"] == "part" },
        Size("gap", "Clearance", "0", 0.05, zero = true))),
    Rectangular("rectangular", "Rectangular Pattern", "pattern", listOf(BODIES, Role("axis", "Direction 1", "An edge, line or axis", STRAIGHT, AXES), Role("axis2", "Direction 2", "Beside the first", STRAIGHT, AXES, optional = true)), listOf(
        Choice("spacing", "Type", listOf("spacing" to "Spacing", "extent" to "Extent")),
        Size("count", "Quantity 1", "3", 1.0, ""),
        Size("distance", "Distance 1", "20", 1.0, flips = true),
        Size("count2", "Quantity 2", "1", 1.0, ""),
        Size("distance2", "Distance 2", "20", 1.0, flips = true) { it["count2"]?.trim() != "1" },
        COPIES)),
    Circular("circular", "Circular Pattern", "circular", listOf(BODIES, Role("axis", "Axis", "A line, axis or round face", STRAIGHT, AXES)), listOf(
        Size("count", "Quantity", "6", 1.0, ""),
        Size("angle", "Angle", "360", 15.0, "°", flips = true),
        COPIES)),
    Mirror("mirror", "Mirror", "mirror", listOf(BODIES, PLANE), listOf(Size("offset", "Offset", "0", 1.0, flips = true), COPIES)),
    Combine("combine", "Combine", "combine", listOf(Role("target", "Target", "Tap the body to change", Native.FACES), Role("tool", "Tools", "Tap the other bodies", Native.FACES, adds = true)), listOf(
        Choice("operation", "Operation", listOf("join" to "Join", "cut" to "Cut", "intersect" to "Intersect")),
        Choice("keep", "Keep Tools", listOf("0" to "No", "1" to "Yes")))),
    Split("split", "Split Body", "split", listOf(BODIES, PLANE), listOf(Size("offset", "Offset", "0", 1.0, flips = true))),
    OffsetPlane("offsetplane", "Offset Plane", "offsetplane", listOf(flat("plane", "Plane")), listOf(Size("distance", "Distance", "10", 1.0, flips = true))),
    AnglePlane("angleplane", "Plane at Angle", "angleplane", listOf(Role("axis", "Line", "An edge, line or axis", STRAIGHT, AXES), flat("plane", "From", "Level, or a plane", true)), listOf(
        Size("angle", "Angle", "45", 15.0, "°", flips = true))),
    Midplane("midplane", "Midplane", "midplane", listOf(flat("plane", "First"), flat("plane2", "Second")), emptyList()),
    TangentPlane("tangentplane", "Tangent Plane", "tangentplane", listOf(Role("face", "Face", "A cylinder or cone", Native.FACES)), listOf(Size("angle", "Angle", "0", 15.0, "°", flips = true))),
    Axis("axis", "Axis Along Edge", "axis", listOf(Role("axis", "Edge", "An edge, line or round face", STRAIGHT)), emptyList()),
    CrossAxis("crossaxis", "Axis of Two Planes", "crossaxis", listOf(flat("plane", "First"), flat("plane2", "Second")), emptyList()),
    NormalAxis("normalaxis", "Upright Axis", "normalaxis", listOf(flat("plane", "Face", "A flat face or plane")), emptyList()),
    Canvas("canvas", "Canvas", "picture", listOf(flat("plane", "Plane")), listOf(
        Size("width", "Width", "100", 5.0),
        Size("x", "X Distance", "0", 1.0, flips = true),
        Size("y", "Y Distance", "0", 1.0, flips = true),
        Size("angle", "Angle", "0", 15.0, "°", flips = true),
        Size("opacity", "Opacity", "60", 10.0, "%"))),
    Svg("svg", "SVG", "importsvg", listOf(flat("plane", "Plane", "Select a plane or flat face")), listOf(
        Size("width", "Width", "100", 5.0),
        Size("x", "X Distance", "0", 1.0, flips = true),
        Size("y", "Y Distance", "0", 1.0, flips = true),
        Size("angle", "Angle", "0", 15.0, "°", flips = true),
        Choice("flip", "Flip", listOf("0" to "None", "1" to "Horizontal", "2" to "Vertical", "3" to "Both")),
        Size("offset", "Offset", "0", 1.0, flips = true))),
    Joint("joint", "Joint", "joint", listOf(
        Role("from", "Moves", "On the part that moves", Native.FACES or Native.EDGES or Native.CURVES),
        Role("to", "Goes To", "Where it should go", Native.FACES or Native.EDGES or Native.PLANES or Native.CURVES, PLANES)), listOf(
        Choice("type", "Type", JOINTS),
        Choice("flip", "Side", listOf("0" to "Facing", "1" to "Turned Over")),
        Size("offset", "Offset", "0", 1.0, flips = true),
        Size("angle", "Angle", "0", 15.0, "°", flips = true)) + MOTION),
    AsBuilt("asbuilt", "As-Built Joint", "asbuilt", listOf(
        Role("from", "Moves", "The joint, on its part", Native.FACES or Native.EDGES or Native.CURVES),
        Role("to", "Stays", "On the other part", Native.FACES or Native.EDGES or Native.PLANES or Native.CURVES)), listOf(Choice("type", "Type", JOINTS)) + MOTION),
    RigidGroup("rigidgroup", "Rigid Group", "rigidgroup", listOf(Role("body", "Parts", "Tap two or more", Native.FACES, adds = true)), emptyList()),
    Ground("ground", "Ground", "ground", listOf(Role("body", "Parts", "Tap a part", Native.FACES, adds = true)), emptyList()),
    Contact("contact", "Contact Set", "contact", listOf(Role("body", "Parts", "Tap two or more", Native.FACES, adds = true)), emptyList()),
    JointOrigin("jointorigin", "Joint Origin", "jointorigin", listOf(Role("at", "Place", "A face or an edge", Native.FACES or Native.EDGES)), listOf(
        Size("x", "X Distance", "0", 1.0, flips = true),
        Size("y", "Y Distance", "0", 1.0, flips = true),
        Size("z", "Z Distance", "0", 1.0, flips = true),
        Size("angle", "Angle", "0", 15.0, "°", flips = true),
        Choice("flip", "Side", listOf("0" to "Outwards", "1" to "Inwards"))));

    /** Has arrows in the view that change its sizes */
    val pulls get() = this == Extrude || this == Move || this == Rectangular || this == OffsetPlane || this == Insert || this == Align || this == Joint || this == Canvas || this == Svg
    /** Makes a plane or an axis, or lays a picture there; no body. */
    val constructs get() = this in OffsetPlane..Canvas || this == JointOrigin

    companion object { fun of(id: String) = entries.firstOrNull { it.id == id } }
}

/** What is entered in the window of a command. [step] is the one that is edited, or -1 for a new one. [offered]: it takes the part that Native.offer() read, the picture of Native.offerPicture() or the drawing of Native.offerSvg(). */
class Form(val kind: Kind, val step: Int = -1, val offered: Boolean = false) {
    val values = mutableStateMapOf<String, String>().apply { for (f in kind.fields) put(f.key, f.first) }
    /** Ids of the view or names, by role. */
    val picks = mutableStateMapOf<String, List<String>>()
    var active by mutableStateOf(kind.roles.firstOrNull())
    /** What the expressions gave, for those that are more than a number. */
    var results by mutableStateOf(emptyMap<String, Double>())

    val ready get() = kind.roles.all { it.optional || !picks[it.key].isNullOrEmpty() }

    fun spec(with: Pair<String, String>? = null, only: Pair<String, String>? = null) = buildString {
        append("kind=").append(kind.id).append('\n')
        for (f in kind.fields) append(f.key).append('=').append(if (with?.first == f.key) with.second else clean(f, values[f.key] ?: f.first)).append('\n')
        for (r in kind.roles) append('@').append(r.key).append('=').append(if (only?.first == r.key) only.second else picks[r.key].orEmpty().joinToString(" ")).append('\n')
        if (offered) append("offer=1\n")
    }
    private fun clean(f: Field, text: String) = if (f is Size) text.replace('\n', ' ').trim() else text

    /** Reads what Document::describe() wrote. */
    fun read(text: String) {
        for (line in text.lines()) {
            val at = line.indexOf('=')
            if (at < 0) continue
            val key = line.substring(0, at)
            val value = line.substring(at + 1)
            if (key.startsWith("@")) picks[key.drop(1)] = value.split(' ').filter { it.isNotEmpty() }
            else if (kind.fields.any { it.key == key }) values[key] = value
        }
    }

    companion object {
        fun ids(picks: List<String>?): List<Int> = picks.orEmpty().mapNotNull { it.toIntOrNull() }
        /** "12,5" is a number too; a comma between arguments of a function is not. */
        fun number(text: String): Double? = text.trim().replace(',', '.').toDoubleOrNull()?.takeIf { it.isFinite() }
    }
}
