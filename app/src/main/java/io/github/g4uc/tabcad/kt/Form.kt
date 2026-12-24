package io.github.g4uc.tabcad.kt

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/** A field of a command that takes items from the 3D view, or one of the [fixed] names. */
class Role(val key: String, val label: String, val prompt: String, val kinds: Int, val fixed: List<Pair<String, String>> = emptyList(), val adds: Boolean = false)

/** A field with a value. [shown] looks at the other values. */
sealed class Field(val key: String, val label: String, val first: String, val shown: (Map<String, String>) -> Boolean)
class Size(key: String, label: String, first: String, val step: Double, val unit: String = "mm", val flips: Boolean = false, shown: (Map<String, String>) -> Boolean = { true }) : Field(key, label, first, shown)
class Choice(key: String, label: String, val options: List<Pair<String, String>>, shown: (Map<String, String>) -> Boolean = { true }) : Field(key, label, options[0].first, shown)

private val PLANES = listOf("p:XY" to "XY", "p:XZ" to "XZ", "p:YZ" to "YZ")
private val AXES = listOf("a:X" to "X", "a:Y" to "Y", "a:Z" to "Z")
private val PROFILE = Role("profile", "Profile", "Select an area or flat face", Native.AREAS or Native.FACES)
private val JOINING = listOf("join" to "Join", "cut" to "Cut", "intersect" to "Intersect", "new" to "New Body")
private val OPERATION = Choice("operation", "Operation", JOINING)

/** The steps of the timeline that have a window. Keys and values are those of Document::apply() in C++. */
enum class Kind(val id: String, val title: String, val glyph: String, val roles: List<Role>, val fields: List<Field>, val limit: String? = null) {
    Sketch("sketch", "Sketch", "sketch",
        listOf(Role("plane", "Plane", "Select a plane or flat face", Native.FACES, PLANES)),
        listOf(Size("offset", "Offset", "0", 1.0, flips = true))),
    Extrude("extrude", "Extrude", "extrude", listOf(PROFILE), listOf(
        Choice("extent", "Extent", listOf("distance" to "Distance", "all" to "All")),
        Choice("direction", "Direction", listOf("one" to "One Side", "two" to "Two Sides", "symmetric" to "Symmetric")),
        Size("distance", "Distance", "10", 1.0, flips = true) { it["extent"] != "all" },
        Size("distance2", "Side 2", "10", 1.0, flips = true) { it["extent"] != "all" && it["direction"] == "two" },
        Size("taper", "Taper Angle", "0", 1.0, "°", flips = true) { it["extent"] != "all" },
        Choice("operation", "Operation", listOf("auto" to "Automatic") + JOINING))),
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
    Shell("shell", "Shell", "shell", listOf(Role("face", "Open Faces", "Select faces to open", Native.FACES)), listOf(Size("thickness", "Thickness", "2", 0.5)), "thickness");

    companion object { fun of(id: String) = entries.firstOrNull { it.id == id } }
}

/** What is entered in the window of a command. [step] is the one that is edited, or -1 for a new one. */
class Form(val kind: Kind, val step: Int = -1) {
    val values = mutableStateMapOf<String, String>().apply { for (f in kind.fields) put(f.key, f.first) }
    /** Ids of the view or names, by role. */
    val picks = mutableStateMapOf<String, List<String>>()
    var active by mutableStateOf(kind.roles.firstOrNull())
    /** What the expressions gave, for those that are more than a number. */
    var results by mutableStateOf(emptyMap<String, Double>())

    val ready get() = kind.roles.all { !picks[it.key].isNullOrEmpty() }

    fun spec(with: Pair<String, String>? = null, only: Pair<String, String>? = null) = buildString {
        append("kind=").append(kind.id).append('\n')
        for (f in kind.fields) append(f.key).append('=').append(if (with?.first == f.key) with.second else clean(f, values[f.key] ?: f.first)).append('\n')
        for (r in kind.roles) append('@').append(r.key).append('=').append(if (only?.first == r.key) only.second else picks[r.key].orEmpty().joinToString(" ")).append('\n')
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
