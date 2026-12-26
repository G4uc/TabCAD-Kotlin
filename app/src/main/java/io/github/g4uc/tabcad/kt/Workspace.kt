package io.github.g4uc.tabcad.kt

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.ImageDecoder
import android.net.Uri
import android.os.SystemClock
import android.os.Build
import android.os.Process
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import androidx.annotation.RequiresApi
import android.system.Os
import android.system.OsConstants
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.time.LocalDate
import java.util.UUID
import java.util.concurrent.Executors
import kotlin.coroutines.resume

/** One step of the timeline. */
class StepInfo(val kind: String, val suppressed: Boolean, val visible: Boolean, val error: String, val label: String) {
    val isSketch get() = kind == Kind.Sketch.id
    val isConstruction get() = Kind.of(kind)?.constructs == true
    val isJoint get() = kind == Kind.Joint.id || kind == Kind.AsBuilt.id
}
/** A line of the browser. [step] is where a sketch, plane or axis is in the timeline. */
class BrowserItem(val kind: String, val id: String, val depth: Int, val visible: Boolean, val step: Int, val paint: String, val name: String)
/** What Measure found: labels with their values, titles without one, and lines for the view. */
class Measured(answer: Array<String>) {
    val rows = answer.filter { !it.startsWith("@") }.map { it.split('\t', limit = 2).let { r -> r[0] to r[1] } }
    val lines = answer.filter { it.startsWith("@") }.map { it.drop(2).split(' ').map(String::toDouble).toDoubleArray() }
}
/** One motion of a joint. */
class JointMove(val key: String, val name: String, val value: Double, val low: Double, val high: Double) { val angle get() = key.startsWith("turn") }
/** A joint that moves; [leader] is the step of the joint that its first motion follows, or -1. */
class JointInfo(row: String) {
    private val words = row.split('\t')
    val step = words[0].toInt()
    val label = words[1]
    val leader = words[2].toInt()
    /** How far the leader and this one go while they are linked */
    val link = words.takeLast(2)
    val moves = words.drop(3).dropLast(2).chunked(5).map { JointMove(it[0], it[1], it[2].toDouble(), it[3].toDouble(), it[4].toDouble()) }
    val free get() = if (leader >= 0) moves.drop(1) else moves
}
/** An open window of the Assemble tab: [tool] is DriveJoints, MotionLink, Interference, PartsList or ExplodedView. */
class Bench(val tool: Command) {
    var ready by mutableStateOf(false)
    var joints by mutableStateOf(emptyList<JointInfo>())
    /** Steps of the chosen joints */
    var first by mutableIntStateOf(-1)
    var second by mutableIntStateOf(-1)
    val joint get() = joints.firstOrNull { it.step == first }
    /** What was entered for the motions, by key */
    val values = mutableStateMapOf<String, String>()
    var error by mutableStateOf<String?>(null)
    var contact by mutableStateOf(false)
    var a by mutableStateOf("1")
    var b by mutableStateOf("1")
    /** Shows how far two joints go that are linked already. */
    fun readLink() {
        val one = joint ?: return
        val two = joints.firstOrNull { it.step == second } ?: return
        if (two.leader == one.step) { a = two.link[0]; b = two.link[1] } else if (one.leader == two.step) { a = one.link[1]; b = one.link[0] }
    }
    var rows by mutableStateOf(emptyList<List<String>>())
    var apart by mutableFloatStateOf(0f)
}
class ParameterInfo(val name: String, val text: String, val value: String) { val wrong get() = value.startsWith("!") }

/** One open part as the UI sees it. The model itself is in C++. */
class Part(val handle: Long, name: String, val id: String = UUID.randomUUID().toString()) {
    var name by mutableStateOf(name)
    var uri by mutableStateOf<Uri?>(null)
    var dirty by mutableStateOf(false)
    var busy by mutableStateOf(false)
    var isMesh by mutableStateOf(false)
    var hasBody by mutableStateOf(true)
    var steps by mutableStateOf(emptyList<StepInfo>())
    var browser by mutableStateOf(emptyList<BrowserItem>())
    var step by mutableIntStateOf(0)
    var areas by mutableIntStateOf(0) // of sketches, visible at the moment
    var undo by mutableStateOf(false)
    var redo by mutableStateOf(false)
    var hasDrawing by mutableStateOf(false)
    var section by mutableStateOf<Section?>(null)
    /** Its drawing, when that is what the tab shows */
    var sheet: Sheet? = null
    /** The same for its Render mode */
    var studio: Studio? = null
    /** The picture that was opened last, also when its tab is closed */
    var picture: Picture? = null
    var parameters by mutableStateOf(emptyList<ParameterInfo>())
    var message by mutableStateOf("")
        private set
    var changes = 0
    var backedUp = -1
    var autosave: Job? = null
    var closed = false // kernel thread only
    val canUndo get() = !busy && undo
    val canRedo get() = !busy && redo
    val canEdit get() = !busy && !isMesh
    fun say(text: String) { message = text; trace("message $text") }
}

/** The freehand pen of the sketch, which stays as it was set in the next sketch too */
class FreePen {
    var width by mutableStateOf("2")
    var rubber by mutableStateOf("5")
    var erases by mutableStateOf(false)
    var joins by mutableStateOf(true)
}
/** The window for files: opens one, puts one into the part in view ([inserts], in place of the one of a [step]), or saves [part] with this [output] (null = the part itself). */
class FileWindow(val part: Part?, val output: Output? = null, val quality: Int = 1, val thenClose: Boolean = false, val name: String = part?.name.orEmpty(), val inserts: Boolean = false, val step: Int = -1) {
    val saves get() = part != null
    val extension get() = output?.extension ?: PART_EXTENSION
    /** Null = Documents/TabCAD */
    var place by mutableStateOf<Place?>(null)
}
const val PART_EXTENSION = ".tabcad"
/** What can be opened */
val READABLE = listOf(PART_EXTENSION, ".stl", ".obj", ".3mf", ".brep")

/** How the open command would end; with an [error] it cannot be done like this. */
class Preview(val error: String? = null, val searching: Boolean = false, val largest: Double? = null) { val failed get() = error != null }

/** The part whose sketch is open. [step] is the edited one, or -1; [version] is the drawing it began with. */
/** [on]: the plane and the offset that a new sketch was begun with */
class SketchSession(val part: Part, val step: Int, val on: Form? = null) { var version = -1; var finishing = false }

class Recent(val uri: Uri, val name: String)

/** Files that other programs read. [kind] is that of Native.write(), except for PDF, which Android writes. */
enum class Output(val title: String, val extension: String, val kind: Int, val type: String) {
    ThreeMf("3MF", ".3mf", Native.THREE_MF, "model/3mf"), Stl("STL", ".stl", Native.STL, "model/stl"), Obj("OBJ", ".obj", Native.OBJ, "model/obj"),
    Pdf("PDF", ".pdf", -1, "application/pdf"), Dxf("DXF", ".dxf", Native.DXF, "image/vnd.dxf"), Csv("CSV", ".csv", Native.CSV, "text/csv");
    companion object { const val PDF = -1; val PRINT = listOf(ThreeMf, Stl, Obj) }
}
/** What a 3D printer will get; [open] edges have a hole beside them. */
class PrintCheck(val triangles: Int, val open: Int, val volume: Double, val size: List<Double>)
const val SHARE_DIR = "share"
private val WHOLE_BODIES = setOf("body", "target", "tool", "edge") // fields that take all of a body
private const val SELECTING_MS = 1500L // after the last tap, when nobody tells whether the finger is still there

/**
 * The open parts, files and automatic backup. Call it from the UI thread; the slow
 * work happens on one background thread, because the geometry kernel wants it so.
 */
class Workspace(private val context: Context, private val settings: Settings) {
    val scene = Scene3D()
    val parts = mutableStateListOf<Part>()
    var current by mutableStateOf<Part?>(null)
        private set
    var problem by mutableStateOf<String?>(null)
    /** The command whose window is open. */
    var form by mutableStateOf<Form?>(null)
        private set
    var sketch by mutableStateOf<SketchSession?>(null)
        private set
    var parametersOpen by mutableStateOf(false)
    /** The 2D drawing that is shown in place of the 3D view. */
    var sheet by mutableStateOf<Sheet?>(null)
        private set
    /** The Render mode is on. */
    var studio by mutableStateOf<Studio?>(null)
        private set
    /** The Picture tab, in place of the 3D view */
    var picture by mutableStateOf<Picture?>(null)
        private set
    var exportOpen by mutableStateOf(false)
    var files by mutableStateOf<FileWindow?>(null)
    var preview by mutableStateOf(Preview())
        private set
    /** Where the arrow of the open command starts, and its direction */
    var pull by mutableStateOf<DoubleArray?>(null)
    /** An arrow is held. A part that takes long to make then shows only the pulled shape; letting go makes the whole. */
    var pulling = false
        set(on) { if (field == on) return; field = on; if (!on && form != null) showPreview() }
    private var longest = 0L // of the exact previews of the open command, in ms
    /** The window of Section Analysis is open; the section itself belongs to the part. */
    var sectioning by mutableStateOf(false); private set
    /** The window of Measure is open. */
    var measuring by mutableStateOf(false); private set
    /** The toolbar is the one for putting parts together. */
    var assembling by mutableStateOf(false)
    var bench by mutableStateOf<Bench?>(null); private set
    private var benchJob: Job? = null
    private var benchWanted = false
    var measured by mutableStateOf<Measured?>(null); private set
    private var measureJob: Job? = null
        private set
    /** Set while the start waits for an answer: open the last parts again (true) or start without them? */
    var reopen by mutableStateOf<CompletableDeferred<Boolean>?>(null)
        private set
    val recent = mutableStateListOf<Recent>()

    private val scope = MainScope()
    private val kernel = Executors.newSingleThreadExecutor { Thread(null, { Process.setThreadPriority(Process.THREAD_PRIORITY_DEFAULT + 4 * Process.THREAD_PRIORITY_LESS_FAVORABLE); it.run() }, "kernel", 16L shl 20) }.asCoroutineDispatcher()
    private val sessionDir = File(context.filesDir, "session")
    private val asideDir = File(context.filesDir, "session-damaged")
    private val sessionFile = File(context.filesDir, "session.json")
    private val recentFile = File(context.filesDir, "recent.json")
    private val startMark = File(context.filesDir, "starting")
    private val backupLock = Mutex()
    private var backupJob: Job? = null
    val freePen = FreePen()
    /** The type of each shape in the sketch that was used last */
    val ways = mutableStateMapOf<Int, Int>()
    /** Of Offset: a copy on one side, on both with a distance for each, or on both with the same one */
    var copies by mutableStateOf(0)
    /** The next text of a sketch */
    var words by mutableStateOf(Words())
    /** The font that was just added, for the text whose window is open */
    var newFont by mutableStateOf<String?>(null)
    private var previewJob: Job? = null
    private var limitJob: Job? = null
    private var waitJob: Job? = null
    private var wanted = false // the newest values are not in a preview yet
    private var onlySelection = false
    /** Entries of the browser whose items are selected in the view */
    var browsed by mutableStateOf(emptySet<String>()); private set
    private var browsing = false
    private var shown: Part? = null
    private val restored = scope.launch { restore() }

    init {
        scene.onSelect = ::picked
        scene.onSketch = ::sketched
        scene.onHolding = { if (form != null) showPreview() }
    }

    private fun launch(block: suspend () -> Unit) = scope.launch { restored.join(); block() }

    /** Runs [block] on the kernel thread, unless the part was closed before its turn came. */
    private suspend fun <T> onKernel(part: Part, closed: T, block: (Long) -> T): T =
        withContext(kernel) { if (part.closed) closed else block(part.handle) }

    // ---- parts -----------------------------------------------------------------

    private fun unusedName(base: String): String =
        generateSequence(1) { it + 1 }.map { if (it == 1) base else "$base $it" }.first { n -> parts.none { it.name == n } }

    private suspend fun add(handle: Long, name: String, id: String? = null): Part {
        val part = if (id == null) Part(handle, name) else Part(handle, name, id)
        refresh(part, withContext(kernel) { Snapshot(handle) })
        parts += part
        return part
    }

    private class Snapshot(handle: Long) {
        val steps = Native.steps(handle).map { line -> line.split('\t', limit = 5).let { StepInfo(it[0], it[1] == "1", it[2] == "1", it[3], it[4]) } }
        val state: IntArray = Native.state(handle)
        val browser = Native.browser(handle).map { line -> line.split('\t', limit = 7).let { BrowserItem(it[0], it[1], it[2].toInt(), it[3] == "1", it[4].toInt(), it[5], it[6]) } }
        val parameters = Native.parameters(handle).toList().chunked(3) { ParameterInfo(it[0], it[1], it[2]) }
    }
    private fun refresh(part: Part, s: Snapshot) {
        part.steps = s.steps
        part.browser = s.browser
        part.step = s.state[0]
        part.isMesh = s.state[1] != 0
        part.hasBody = s.state[2] != 0
        part.undo = s.state[3] != 0
        part.redo = s.state[4] != 0
        part.areas = s.state[5]
        part.hasDrawing = s.state[6] != 0
        part.parameters = s.parameters
        trace("step ${part.step} of ${s.steps.size - 1}: ${s.steps.drop(1).joinToString { it.label + if (it.error.isEmpty()) "" else " (${it.error})" }}")
    }

    fun select(part: Part) {
        if (part === current) return
        if (sketch != null) { scope.launch { if (leaveSketch()) select(part) }; return }
        closeForm()
        closeMeasure()
        parametersOpen = false
        exportOpen = false
        current?.sheet = sheet
        sheet = part.sheet
        studio = part.studio
        picture = part.picture?.takeIf { it.open }
        resetPicking()
        scene.covered = sheet != null || picture != null
        browsed = emptySet()
        current = part
        trace("tabs ${parts.size} current ${part.name}")
        scope.launch {
            val (error, now) = onKernel(part, null) { Native.setActive(it, true) to Snapshot(it) } ?: return@launch
            if (part !in parts) return@launch
            if (current !== part) { rest(part); return@launch } // another tab was tapped meanwhile
            error?.let(part::say)
            scene.show(Native.scene(part.handle))
            scene.setSection(part.section)
            scene.setStudio(part.studio)
            refresh(part, now)
            val old = shown
            shown = part
            if (old != null && old !== part && old in parts) rest(old)
            if (sheet?.part === part) draw(null)
        }
        scheduleBackup()
    }
    private suspend fun rest(part: Part) { onKernel(part, null) { if (part === current) null else Native.setActive(it, false) } }

    fun newFile() = create("Untitled", "New file", Native::newFile)
    private fun create(name: String, message: String, make: () -> Long) = launch { createNow(name, message, make) }
    private suspend fun createNow(name: String, message: String, make: () -> Long) {
        val handle = withContext(kernel) { make() }
        if (handle == 0L) { problem = "The part could not be created."; return }
        add(handle, unusedName(name)).also { it.say(message); select(it) }
    }

    fun close(part: Part) {
        val index = parts.indexOf(part)
        if (index < 0) return
        if (sketch?.part === part) { sketch = null; scene.closeSketch() }
        if (current === part) { closeMeasure(); form = null; stopPreview(); resetPicking() }
        if (sheet?.part === part) closeDrawing()
        if (picture?.part === part) closePicture()
        if (studio?.part === part) closeRender()
        parts.removeAt(index)
        scope.launch(kernel) { part.closed = true; Native.free(part.handle); File(sessionDir, part.id).delete() }
        if (shown === part) shown = null
        part.autosave?.cancel()
        if (parts.isEmpty()) newFile()
        else if (current === part) select(parts[index.coerceAtMost(parts.size - 1)])
        scheduleBackup()
    }

    // ---- modelling ---------------------------------------------------------------

    /** Changes the part. [done] is the message, or null for the name of the current step. */
    private fun change(part: Part, done: String?, action: (Long) -> String?) {
        if (!part.canEdit || sketch != null) return
        part.busy = true
        launch {
            val result = onKernel(part, null) { action(it) to Snapshot(it) }
            part.busy = false
            val (error, after) = result ?: return@launch
            if (error != null) { part.say(error); return@launch }
            changed(part, after, done)
            closeForm(false)
        }
    }
    private fun changed(part: Part, after: Snapshot, done: String?) {
        val wrong = after.steps.count { it.error.isNotEmpty() }
        val more = wrong > part.steps.count { it.error.isNotEmpty() }
        if (part === current) closeBench() // what it shows is not true any more
        refresh(part, after)
        touch(part)
        part.say(if (more) "$wrong step${if (wrong == 1) "" else "s"} in the timeline cannot be done any more" else done ?: part.steps[part.step].label)
        if (shown === part) scene.contentChanged()
        if (studio?.part === part && !part.hasBody) closeRender()
        sheet?.let { if (it.part === part) draw(null) }
    }
    private fun touch(part: Part) {
        part.dirty = true
        part.changes++
        scheduleBackup()
        scheduleAutosave(part)
    }

    private fun history(what: Int, step: Int, message: String?) {
        val part = current ?: return
        if (form != null) { closeForm(); if (what == Native.UNDO || what == Native.REDO) return } // the first undo is for the open command
        change(part, message) { Native.history(it, what, step) }
    }
    fun undo() { picture?.let { it.undo(); trace(it); return }; if (sketch != null) scene.sketchDo(Native.SKETCH_UNDO) else history(Native.UNDO, 0, "Undone") }
    fun redo() { picture?.let { it.redo(); trace(it); return }; if (sketch != null) scene.sketchDo(Native.SKETCH_REDO) else history(Native.REDO, 0, "Redone") }
    fun goTo(step: Int) {
        val part = current ?: return
        if (step == part.step || step !in part.steps.indices) return
        history(Native.GO_TO, step, "Showing ${part.steps[step].let { if (it.kind == "new") "the empty part" else it.label }}")
    }
    fun delete(step: Int) = history(Native.DELETE, step, "Step deleted")
    fun suppress(step: Int, on: Boolean) = history(if (on) Native.SUPPRESS else Native.BRING_BACK, step, if (on) "Step suppressed" else "Step is back")
    /** An SVG becomes a sketch, whose curves can be changed one by one. */
    fun loosen(step: Int) = history(Native.LOOSEN, step, "The SVG is a sketch now")
    fun showSketch(step: Int, on: Boolean) = history(if (on) Native.SHOW else Native.HIDE, step, (current?.steps?.getOrNull(step)?.label ?: "Sketch") + if (on) " shown" else " hidden")

    /** Folders, names and hidden bodies; see Document::arrange() in C++. */
    fun arrange(command: String, done: String) {
        val part = current ?: return
        if (form != null) closeForm()
        change(part, done) { Native.arrange(it, command) }
        trace("arrange $command")
    }
    /** A tap on an entry of the browser selects what belongs to it, for the open command as well. */
    fun browse(item: BrowserItem) {
        val part = current ?: return
        if (sectioning && sketch == null && item.kind == "plane") { cutAlong(item); return }
        if (sketch != null || sheet != null || picture != null || measuring || sectioning || part.isMesh || item.kind == "canvas" || studio != null && item.step >= 0) return
        val at = part.browser.indexOf(item)
        val inside = part.browser.drop(at + 1).takeWhile { it.depth > item.depth }
        val entries = (if (item.kind == "body" || item.step >= 0) listOf(item) else inside.filter { it.kind == "body" }).filter { it.visible }.map { it.id }
        if (entries.isEmpty()) { part.say(if (item.visible) "${item.name} is empty" else "${item.name} is hidden"); return }
        launch {
            val ids = onKernel(part, null) { doc -> entries.flatMap { Native.idsOf(doc, it).toList() } } ?: return@launch
            if (part !== current || sketch != null) return@launch
            val f = form
            val role = f?.active
            val fits = when {
                f == null -> ids
                role == null -> emptyList()
                item.kind == "sketch" || item.kind == "svg" -> if (role.kinds and Native.AREAS != 0) ids.filter { it and Native.AREA_BIT != 0 } else if (role.key == "path") ids.filter { it and Native.CURVE_BIT != 0 } else emptyList()
                item.kind == "plane" -> if (role.kinds and Native.PLANES != 0) ids else emptyList()
                item.kind == "axis" -> if (role.key.startsWith("axis") || role.key == "to" || role.key == "from" && f.kind != Kind.Align) ids else emptyList()
                role.key in WHOLE_BODIES -> ids
                else -> emptyList() // it wants one face or line
            }
            if (fits.isEmpty()) { part.say(if (f == null) "Nothing of ${item.name} is shown" else "${f.kind.title} does not take ${item.name} here"); return@launch }
            val more = scene.holding || role?.adds == true
            val taken = item.id in browsed
            val now = if (!more) fits else if (taken) scene.selected - fits.toSet() else (scene.selected + fits).distinct()
            browsing = true
            if (f == null || role == null) scene.select(now) else { f.picks[role.key] = now.map(Int::toString); use(role); if (!scene.holding && !role.adds) advance() }
            browsing = false
            browsed = if (!more) setOf(item.id) else if (taken) browsed - item.id else browsed + item.id
            trace("browsed ${browsed.joinToString(" ")} items ${now.size}")
        }
    }
    fun showItem(item: BrowserItem) {
        if (item.step >= 0) showSketch(item.step, !item.visible)
        else arrange("hide ${item.id} ${if (item.visible) 1 else 0}", if (item.visible) "${item.name} hidden" else "${item.name} shown")
    }

    /** Changes or, behind the last one, adds a parameter. The answer is null, or what is wrong. */
    suspend fun setParameter(index: Int, name: String, text: String): String? = parameter { Native.setParameter(it, index, name.trim(), text.trim()) }
    suspend fun removeParameter(index: Int): String? = parameter { Native.removeParameter(it, index) }
    private suspend fun parameter(action: (Long) -> String?): String? {
        val part = current ?: return null
        if (!part.canEdit || sketch != null) return null
        part.busy = true
        val result = onKernel(part, null) { action(it) to Snapshot(it) }
        part.busy = false
        val (error, after) = result ?: return null
        if (error == null) changed(part, after, "Parameters changed")
        return error
    }

    // ---- the 2D drawing -----------------------------------------------------------------

    fun openDrawing() {
        closeMeasure()
        val part = current ?: return
        if (!part.canEdit || !part.hasBody || sketch != null || sheet != null || studio != null) return
        val closing = closeForm()
        sheet = Sheet(part)
        scene.covered = true
        launch {
            closing?.join()
            if (!part.hasDrawing) part.say("Drawing created")
            draw("open ${LocalDate.now()}|${part.name.replace('\n', ' ')}\n${settings.titleBlock}")
        }
    }
    fun closeDrawing() {
        sheet?.part?.sheet = null
        if (sheet == null) return
        sheet = null
        scene.covered = false
    }
    /** What the dimension tool would take there; x, y ... on the paper. Only the last place counts. */
    suspend fun edgeNear(s: Sheet, x: Float, y: Float, reach: Float): FloatArray? = onKernel(s.part, null) { Native.edgeNear(it, x, y, reach) }
    /** Sends a command of Document::draw(), or null to only look at the paper again. Only "open" has several lines. */
    fun draw(command: String?) {
        val s = sheet ?: return
        launch {
            val (error, paper, after) = onKernel(s.part, null) { h -> Triple(command?.let { Native.draw(h, if (it.startsWith("open ")) it else it.replace('\n', ' ')) }, Paper.read(h, true), Snapshot(h)) } ?: return@launch
            if (sheet !== s) return@launch
            error?.let(s.part::say)
            val had = s.part.hasDrawing
            refresh(s.part, after)
            if (paper == null) { closeDrawing(); return@launch } // its creation was undone, or there is no body
            val before = s.paper
            s.paper = paper
            if (command != null && (if (before == null) !had else before.text != paper.text)) touch(s.part)
            trace("sheet scale ${paper.scale} picks ${paper.picks} view ${paper.view} dimension ${paper.dimension} dimensions ${paper.held.count { it.dimension }}")
        }
    }

    // ---- the Picture tab ---------------------------------------------------------------

    fun openPicture() {
        val part = current ?: return
        if (!part.canEdit || sketch != null || sheet != null || studio != null || picture != null) return
        closeMeasure()
        closeSection()
        closeForm()
        val p = part.picture ?: Picture(part).also { part.picture = it }
        p.open = true
        picture = p
        scene.covered = true
    }
    fun closePicture() {
        val p = picture ?: return
        p.open = false
        picture = null
        scene.covered = false
    }
    fun loadPicture(uri: Uri) = launch {
        val p = picture ?: return@launch
        val name = withContext(Dispatchers.IO) { displayName(uri) }
        val read = withTemp { temp -> withContext(Dispatchers.IO) { runCatching { copy(uri, temp); Picture.decode(temp).let { it to Native.transparent(it) } } } }
        read.onFailure { problem = "$name: ${if (it is IOException && it !is ImageDecoder.DecodeException) it.message else "This is not a picture that Android can read."}" }
        read.onSuccess { (bitmap, transparent) -> p.take(name, bitmap, transparent); trace("picture $name ${bitmap.width} x ${bitmap.height} transparent $transparent"); trace(p) }
    }
    /** Looks for the outlines again; while that takes longer than the next change, only the newest counts. */
    fun trace(p: Picture) {
        if (p.bitmap == null) return
        p.tracing = true
        if (p.tracer?.isActive == true) return
        p.tracer = scope.launch {
            var done: Any? = null
            while (true) {
                val bitmap = p.bitmap ?: break
                val options = p.options()
                val edit = p.edit
                val now = listOf(bitmap, options.toList(), edit.strokes)
                if (now == done) break
                done = now
                val strokes = p.strokes()
                p.outlines = withContext(Dispatchers.Default) {
                    val svg = arrayOfNulls<String>(1)
                    val about = DoubleArray(4)
                    Native.trace(bitmap, options, strokes, svg, about)?.let { Outlines(it, svg[0].orEmpty(), about) }
                }
            }
            p.tracing = false
            p.outlines?.let { trace("traced ${it.count} outlines ${it.curves} curves level ${it.level.toInt()} full ${it.full}") }
        }
    }
    /** Asks for a plane; the sketch on it gets the outlines. */
    fun pictureToSketch() {
        val p = picture ?: return
        val file = p.svg() ?: run { p.part.say("The picture has no outlines"); return }
        if (!p.part.canEdit) return
        closePicture()
        launch { placeSvg(p.part, p.name, file, emptyList(), null) }
    }
    fun pictureOnPlane() {
        val p = picture ?: return
        val part = p.part
        if (!part.canEdit) return
        part.busy = true
        launch {
            val made = withContext(Dispatchers.Default) { runCatching { p.result() }.getOrNull() }
            val error = if (made == null) "This picture cannot be used." else onKernel(part, null) { Native.offerPicture(it, made) }
            part.busy = false
            if (error != null) { problem = error; return@launch }
            if (current !== part || picture !== p) { onKernel(part, Unit) { Native.withdraw(it) }; return@launch }
            closePicture()
            open(Form(Kind.Canvas, offered = true).apply { values["width"] = Format.number(p.area.width * p.edit.mm) })
        }
    }

    // ---- the Render mode -------------------------------------------------------------

    fun openRender() {
        val part = current ?: return
        if (part.busy || !part.hasBody || sketch != null || sheet != null || studio != null) return
        closeMeasure()
        val closing = closeForm()
        val s = Studio(part)
        studio = s
        part.studio = s
        resetPicking()
        scene.select(emptyList())
        launch {
            closing?.join()
            onKernel(part, null) { Native.studio(it) }?.let(s::read)
            if (studio === s) showStudio()
        }
    }
    fun closeRender() {
        val s = studio ?: return
        closeSection()
        s.part.studio = null
        studio = null
        resetPicking()
        scene.select(emptyList())
        scene.setStudio(null)
    }
    fun showStudio() { if (studio?.part === shown) scene.setStudio(studio) }
    private fun chooseBodies(s: Studio, ids: List<Int>) {
        if (ids.isEmpty()) { s.bodies = emptySet(); return }
        launch {
            s.bodies = onKernel(s.part, emptySet()) { Native.bodiesOf(it, ids.toIntArray()).toSet() }
            trace("render bodies ${s.bodies.joinToString(" ")}")
        }
    }
    /** For the selected bodies, or for all of them */
    fun paint(paint: Paint) {
        val s = studio ?: return
        val part = s.part
        if (part.busy) return
        part.busy = true
        val bodies = if (s.bodies.isEmpty()) "-" else s.bodies.joinToString(",")
        launch {
            val result = onKernel(part, null) { Native.render(it, "paint $bodies $paint") to Snapshot(it) }
            part.busy = false
            val (error, after) = result ?: return@launch
            if (error != null) { part.say(error); return@launch }
            s.own = paint
            refresh(part, after)
            if (!part.isMesh) touch(part)
            part.say("${s.about}: ${paint.material.title}")
            if (shown === part) scene.redraw()
            trace("painted $bodies $paint")
        }
    }
    /** Keeps light, shadow or background in the file, see Document::render() in C++. */
    fun studioChanged(command: String) {
        val s = studio ?: return
        showStudio()
        launch { if (onKernel(s.part, "") { Native.render(it, command) } == null && !s.part.isMesh) touch(s.part) }
    }

    fun savePicture() = makePicture { part, image ->
        val name = Library.clean(part.name).ifEmpty { "Picture" }
        if (!withContext(Dispatchers.IO) { runCatching { library.picture(name) { image.compress(Bitmap.CompressFormat.PNG, 100, it) } }.getOrElse { trace("picture not saved: $it"); false } }) return@makePicture false
        part.say("Picture saved to ${Library.PICTURES}")
        true
    }
    /** Makes a picture for another app; [then] gets the file. */
    fun sharePicture(then: (File) -> Unit) = makePicture { part, image ->
        val file = withContext(Dispatchers.IO) { shareFile(part.name, ".png") }
        val done = withContext(Dispatchers.IO) { runCatching { FileOutputStream(file).use { image.compress(Bitmap.CompressFormat.PNG, 100, it) } }.getOrDefault(false) }
        if (done) then(file)
        done
    }
    private fun makePicture(use: suspend (Part, Bitmap) -> Boolean) {
        val s = studio ?: return
        val view = scene.surface ?: return
        if (s.making || view.width < 1 || view.height < 1) return
        s.making = true
        s.part.say("Making the picture…")
        launch {
            val scale = PICTURE_SIZE.toDouble() / maxOf(view.width, view.height)
            val width = (view.width * scale).toInt()
            val height = (view.height * scale).toInt()
            val image = runCatching { Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888) }.getOrNull()
            val drawn = image != null && suspendCancellableCoroutine<Boolean> { next -> view.picture(image) { next.resume(it) } }
            image?.setHasAlpha(s.backdrop == Studio.BACKDROPS.lastIndex)
            val done = image != null && drawn && use(s.part, image)
            image?.recycle()
            s.making = false
            if (!done) { s.part.say(""); problem = "The picture could not be made." }
            trace("picture $width x $height $done")
        }
    }

    // ---- measuring -------------------------------------------------------------------

    fun openMeasure() {
        val part = current ?: return
        if (measuring || sketch != null || sheet != null || studio != null || part.busy) return
        val picked = scene.selected
        val closing = closeForm()
        launch {
            closing?.join()
            if (part !== current || form != null || sketch != null) return@launch
            measuring = true
            measured = null
            scene.watched = true
            scene.pickable(Native.ANYTHING or Native.POINTS, adding = true, boxes = false)
            if (closing == null && picked.isNotEmpty()) measure(picked)
        }
    }
    fun closeMeasure() {
        closeSection()
        closeBench()
        if (!measuring) return
        measuring = false
        measured = null
        measureJob?.cancel()
        scene.watched = false
        resetPicking()
        scene.select(emptyList())
    }
    /** The third tap starts again, unless a finger holds the others. */
    private fun measure(ids: List<Int>) {
        val part = current ?: return
        measureJob?.cancel()
        if (ids.isEmpty()) { measured = null; return }
        if (ids.size == 3 && !scene.holding) { val last = ids.takeLast(1); scene.select(last); measure(last); return }
        val revision = Native.viewRevision(scene.handle)
        measureJob = launch {
            val answer = onKernel(part, null) { Native.measure(it, ids.toIntArray(), revision) } ?: return@launch
            if (!measuring) return@launch
            measured = Measured(answer)
            trace("measured ${answer.joinToString("; ").replace('\t', ' ')}")
        }
    }

    // ---- the Assemble tab --------------------------------------------------------------

    /** What is selected goes into it. */
    fun newComponent() {
        val part = current ?: return
        val ids = scene.selected.toIntArray()
        if (form != null) closeForm()
        change(part, "Component added") { Native.arrange(it, "new component " + Native.bodiesOf(it, ids).joinToString(" ")) }
        trace("arrange new component")
    }
    fun toggleBench(tool: Command) {
        val part = current ?: return
        val same = bench?.tool == tool
        closeMeasure()
        if (same || part.busy || sketch != null) return
        val closing = closeForm()
        launch {
            closing?.join()
            if (part !== current || form != null || sketch != null || bench != null) return@launch
            val b = Bench(tool)
            bench = b
            trace("bench $tool")
            val (joints, rows) = onKernel(part, null) { doc ->
                when (tool) {
                    Command.DriveJoints, Command.MotionLink -> Native.joints(doc) to emptyArray<String>()
                    Command.Interference -> emptyArray<String>() to Native.interference(doc)
                    Command.PartsList -> emptyArray<String>() to Native.partsList(doc)
                    else -> emptyArray<String>() to emptyArray<String>()
                }
            } ?: return@launch
            if (bench !== b) return@launch
            b.joints = joints.map(::JointInfo)
            b.rows = rows.map { it.split('\t') }
            trace("bench ${joints.size} joints, ${rows.joinToString("; ").replace('\t', ' ')}")
            if (tool == Command.Interference) scene.previewChanged(emptyList())
            if ((tool == Command.DriveJoints || tool == Command.MotionLink) && b.joints.isEmpty()) { part.say("No joint here can move"); closeBench(); return@launch }
            b.first = (b.joints.firstOrNull { it.leader < 0 } ?: b.joints.firstOrNull())?.step ?: -1
            b.second = b.joints.firstOrNull { it.step != b.first }?.step ?: -1
            b.readLink()
            b.ready = true
            if (tool == Command.ExplodedView) { b.apart = 1f; explodeTo() }
        }
    }
    /** The view shows the parts where they are again. */
    fun closeBench() {
        if (bench == null) return
        bench = null
        benchWanted = false
        val part = current ?: return
        launch { if (onKernel(part, null) { Native.endPreview(it) } != null && shown === part && form == null) scene.previewChanged(emptyList()) }
    }
    /** Runs [step] with the newest values as long as there are new ones. */
    private fun follow(b: Bench, step: suspend (Part) -> Unit) {
        benchWanted = true
        if (benchJob?.isActive == true) return
        val part = current ?: return
        benchJob = launch { while (benchWanted && bench === b && current === part) { benchWanted = false; step(part) } }
    }
    private fun Bench.motion(): String = joint?.free.orEmpty().mapNotNull { m -> Form.number(values[m.key] ?: return@mapNotNull null)?.let { "${m.key}=$it" } }.joinToString("\n")
    /** Shows the joint where it was moved to; null: another joint was chosen, and all of them are where they were. */
    fun driveTo(joint: JointInfo?) {
        val b = bench ?: return
        if (joint == null) { b.values.clear(); b.contact = false }
        b.error = null
        follow(b) { part ->
            val step = b.first
            val spec = b.motion()
            val revision = Native.viewRevision(scene.handle)
            val reached = arrayOfNulls<String>(1)
            val error = onKernel(part, "") { if (spec.isEmpty()) { Native.endPreview(it); null } else Native.drive(it, step, spec, revision, true, reached) }
            if (error == "" || bench !== b || step != b.first) return@follow
            b.error = error
            b.contact = reached[0]?.startsWith("Contact") == true
            if (b.contact && !benchWanted) for (m in reached[0].orEmpty().split('\t').drop(1).chunked(2)) if (m[0] in b.values) b.values[m[0]] = Format.number(m[1].toDouble())
            trace("driven ${error ?: spec.replace('\n', ' ')}${if (b.contact) " contact" else ""}")
            scene.previewChanged(emptyList())
        }
    }
    fun keepDrive() {
        val b = bench ?: return
        val part = current ?: return
        val spec = b.motion()
        if (spec.isEmpty()) { closeBench(); return }
        val step = b.first
        val revision = Native.viewRevision(scene.handle)
        benchWanted = false
        change(part, "${b.joint?.label ?: "Joint"} moved") { Native.drive(it, step, spec, revision, false, arrayOfNulls(1)).also { e -> if (e != null) b.error = e } }
    }
    fun keepLink(ends: Boolean) {
        val b = bench ?: return
        val part = current ?: return
        change(part, if (ends) "Motion link removed" else "Joints linked") { Native.link(it, b.first, b.second, if (ends) "" else (Form.number(b.a) ?: 1.0).toString(), (Form.number(b.b) ?: 1.0).toString()) }
    }
    fun explodeTo() {
        val b = bench ?: return
        follow(b) { part -> val by = b.apart.toDouble(); onKernel(part, Unit) { Native.explode(it, by) }; if (bench === b) scene.previewChanged(emptyList()) }
    }

    // ---- Section Analysis ------------------------------------------------------------

    /** The button at the bottom: opens and closes the window. In a sketch it only takes a section away. */
    fun toggleSection() {
        val part = current ?: return
        when {
            sketch != null -> cut(null)
            sectioning -> closeSection()
            sheet == null && !part.busy && part.hasBody -> {
                val closing = closeForm()
                closeMeasure()
                launch {
                    closing?.join()
                    if (part !== current || form != null || sketch != null) return@launch
                    val before = part.section
                    if (before == null) cutAlong("XZ") else scene.reach(before.x, before.y, before.z).let { cut(before.copy(low = it.start, high = it.endInclusive, at = before.at.coerceIn(it))) } // the part may have another size now
                    sectioning = true
                    scene.pickable(if (studio == null) Native.FACES or Native.PLANES else Native.FACES)
                    scene.select(emptyList())
                }
            }
        }
    }
    fun closeSection() {
        if (!sectioning) return
        sectioning = false
        resetPicking()
    }
    fun cut(section: Section?) {
        val part = current ?: return
        if (part.section == section) return
        part.section = section
        scene.setSection(section)
    }
    /** Through the middle of the part, and the half in front is taken away. */
    fun cutAlong(plane: String) {
        val n = when (plane) { "XY" -> floatArrayOf(0f, 0f, 1f); "XZ" -> floatArrayOf(0f, 1f, 0f); else -> floatArrayOf(1f, 0f, 0f) }
        cutThrough(plane, n, null)
    }
    /** At the place [at], or through the middle when that is not inside the part; the half in front is taken away. */
    private fun cutThrough(plane: String, n: FloatArray, at: Float?) {
        val eye = scene.towardsEye()
        val side = if (n[0] * eye[0] + n[1] * eye[1] + n[2] * eye[2] < 0) -1f else 1f
        val reach = scene.reach(n[0] * side, n[1] * side, n[2] * side)
        val whole = Section(plane, n[0] * side, n[1] * side, n[2] * side, reach.start, reach.endInclusive, reach.endInclusive, true)
        val here = at?.times(side)
        cut(if (here != null && here > reach.start + 0.001f && here < reach.endInclusive - 0.001f) whole.copy(at = here)
            else whole.deep(Format.number(whole.size / 2.0).toFloatOrNull() ?: 0f))
    }
    /** Along a flat face or a construction plane */
    private fun cutAlongFace(id: Int) {
        val part = current ?: return
        val revision = Native.viewRevision(scene.handle)
        launch {
            val face = onKernel(part, null) { Native.facePlane(it, id, revision) }
            if (!sectioning || part !== current) return@launch
            scene.select(emptyList())
            if (face == null) part.say("A section needs a flat face or a plane") else cutThrough(if (kindOf(id) == Native.PLANES) "Plane" else "Face", face, face[3])
        }
    }
    /** Along a construction plane of the browser, also when it is hidden */
    fun cutAlong(plane: BrowserItem) {
        val part = current ?: return
        launch {
            val found = onKernel(part, null) { Native.stepPlane(it, plane.step) }
            if (!sectioning || part !== current) return@launch
            if (found == null) part.say("${plane.name} cannot be used") else cutThrough(plane.name, found, found[3])
        }
    }

    // ---- windows of commands ---------------------------------------------------------

    fun start(kind: Kind) {
        val part = current ?: return
        if (sketch != null) { startFromSketch(part, kind); return }
        if (!part.canEdit || form?.kind == kind && form?.step == -1) return
        val editing = (form?.step ?: -1) >= 0
        val picked = if (editing) emptyList() else scene.selected // ids of the edited step mean something else
        val closing = closeForm()
        if (editing) launch { closing?.join(); start(part, kind, picked) } else start(part, kind, picked)
    }
    /** Finishes the sketch and goes on with the areas that are selected in it. */
    private fun startFromSketch(part: Part, kind: Kind) {
        val areas = Native.sketchAreas(scene.handle)
        val edited = sketch?.step ?: return
        if (areas.isEmpty()) return
        launch {
            if (!leaveSketch() || current !== part) return@launch
            val step = if (edited < 0) part.step else edited
            val (ids, after) = onKernel(part, null) { Native.areaIds(it, step, areas) to Snapshot(it) } ?: return@launch // shows a sketch that was used before
            if (current !== part) return@launch
            refresh(part, after)
            scene.contentChanged()
            trace("areas of the sketch ${ids.size}")
            start(part, kind, ids.toList())
        }
    }
    private fun start(part: Part, kind: Kind, picked: List<Int>) {
        if (part !== current || form != null) return
        val next = Form(kind)
        kind.roles.firstOrNull()?.let { role ->
            var fitting = picked.filter { role.kinds and kindOf(it) != 0 }
            if (fitting.isEmpty() && role.kinds and Native.AREAS != 0 && part.areas == 1) fitting = listOf(Native.AREA_BIT or 1) // there is no other
            if (fitting.isEmpty() && role.key == "body" && part.browser.count { it.kind == "body" } == 1) fitting = listOf(1) // any face stands for the only body
            next.picks[role.key] = fitting.map(Int::toString)
            val other = kind.roles.getOrNull(1)
            if (fitting.size == 2 && (other?.key == "plane2" || other?.key == "to")) { next.picks[role.key] = listOf("${fitting[0]}"); next.picks[other.key] = listOf("${fitting[1]}") }
        }
        open(next)
        if (kind == Kind.Sketch) beginIfPicked() else advance()
    }
    /** Opens the window of a step; the view shows the part as it was before that step. */
    fun editStep(step: Int, offered: Boolean = false) {
        val part = current ?: return
        val kind = Kind.of(part.steps.getOrNull(step)?.kind ?: return) ?: return
        if (!part.canEdit || sketch != null || studio != null) return
        closeForm()
        part.busy = true
        launch {
            val result = onKernel(part, null) { (Native.edit(it, step) to Native.describe(it, step)) to Snapshot(it) }
            part.busy = false
            val (answer, after) = result ?: return@launch
            answer.first?.let { part.say(it); return@launch }
            refresh(part, after)
            if (current !== part) { onKernel(part, Unit) { Native.endEdit(it) }; return@launch }
            scene.contentChanged()
            open(Form(kind, step, offered).apply { read(answer.second) })
        }
    }
    private fun open(next: Form) {
        closeMeasure()
        form = next
        preview = Preview()
        pull = null
        longest = 0
        scene.watched = next.kind.pulls
        trace("form ${next.kind.id} ${next.step}")
        use(next.active)
    }
    /** Taps in the view go into this field from now on. */
    fun use(role: Role?) {
        val f = form ?: return
        f.active = role
        scene.pickable((role?.kinds ?: 0) or if (f.kind == Kind.Sketch || f.kind == Kind.Svg) Native.ORIGIN else 0, role?.adds == true)
        scene.select(Form.ids(f.picks[role?.key]), f.kind.roles.filter { it !== role }.flatMap { Form.ids(f.picks[it.key]) })
    }
    fun pickFixed(role: Role, name: String) {
        val f = form ?: return
        f.picks[role.key] = listOf(name)
        use(role)
        if (f.kind == Kind.Sketch) beginIfPicked() else advance()
    }
    private fun kindOf(id: Int) = when {
        id and Native.EDGE_BIT != 0 -> Native.EDGES
        id and Native.AREA_BIT != 0 -> Native.AREAS
        id and Native.CURVE_BIT != 0 -> Native.CURVES
        id and Native.PLANE_BIT != 0 -> Native.PLANES
        else -> Native.FACES
    }
    private fun picked(ids: List<Int>) {
        if (!browsing) browsed = emptySet()
        if (scene.projecting) { if (ids.isNotEmpty()) project(ids); return }
        if (measuring) { measure(ids); return }
        if (sectioning) { ids.lastOrNull()?.let(::cutAlongFace); return }
        studio?.let { chooseBodies(it, ids); return }
        val f = form ?: return
        val role = f.active ?: return
        ids.firstNotNullOfOrNull(Native::originOf)?.let { trace("origin plane $it"); pickFixed(role, it); return }
        val before = f.picks[role.key].orEmpty()
        if (ids.isEmpty() && Form.ids(before).isEmpty()) return // a plane or axis was chosen by name
        val now = ids.map(Int::toString)
        if (now == before) return
        f.picks[role.key] = now
        if (ids.isEmpty()) return
        if (f.kind == Kind.Sketch) beginIfPicked() else if (!scene.holding && !role.adds) advance()
    }
    /** After the first field is filled, taps go into the next empty one. */
    private fun advance() {
        val f = form ?: return
        if (f.picks[f.active?.key].isNullOrEmpty()) return
        val next = f.kind.roles.firstOrNull { !it.optional && f.picks[it.key].isNullOrEmpty() } ?: return
        use(next)
        if (f.kind != Kind.Revolve || next.key != "axis") return
        val part = current ?: return
        launch { // the centreline of the sketch is meant to be the axis
            val axis = onKernel(part, 0) { Native.centreOf(it, Form.ids(f.picks["profile"]).toIntArray()) }
            if (axis == 0 || form !== f || !f.picks[next.key].isNullOrEmpty()) return@launch
            f.picks[next.key] = listOf(axis.toString())
            if (f.active === next) use(next)
        }
    }

    fun confirm() {
        val f = form ?: return
        val part = current ?: return
        if (!f.ready || preview.failed) return
        if (f.kind == Kind.Sketch && f.step < 0) { beginIfPicked(); return }
        val spec = f.spec()
        val revision = Native.viewRevision(scene.handle)
        stopPreview()
        change(part, if (f.step < 0) null else "${f.kind.title} changed") { Native.apply(it, f.step, spec, revision, false) }
    }
    /** Closes the window; with [undone] the part looks as if nothing had happened. */
    fun closeForm(undone: Boolean = true): Job? {
        val f = form ?: return null
        form = null
        pull = null
        scene.watched = false
        stopPreview()
        preview = Preview()
        resetPicking()
        val part = current ?: return null
        if (!undone) return null
        scene.select(emptyList())
        return scope.launch {
            val after = onKernel(part, null) { Native.endPreview(it); if (f.offered) Native.withdraw(it); if (f.step >= 0) Native.endEdit(it); if (Native.darken(it) || f.step >= 0) Snapshot(it) else null }
            if (after != null) refresh(part, after)
            if (shown === part) { if (after != null) scene.contentChanged() else scene.previewChanged(emptyList()) }
        }
    }
    private fun resetPicking() = scene.pickable(if (studio != null) Native.FACES else Native.ANYTHING, boxes = studio == null)
    private fun stopPreview() { wanted = false; onlySelection = false; previewJob?.cancel(); limitJob?.cancel(); waitJob?.cancel() }

    /**
     * Shows the result with the newest values. A preview that is being made is still shown when it is ready, so that
     * the part follows an arrow all the time; what was entered meanwhile comes right after it.
     */
    fun showPreview() {
        val f = form ?: return
        val part = current ?: return
        limitJob?.cancel()
        waitJob?.cancel()
        if (scene.holding && f.kind.roles.isNotEmpty() && f.kind != Kind.Sketch) { // several are being selected: only the selection is shown
            showSelection(part)
            if (scene.assumed) waitJob = launch { delay(SELECTING_MS); makePreview(f, part) }
        } else makePreview(f, part)
    }
    private fun showSelection(part: Part) {
        wanted = false
        previewJob?.cancel()
        preview = Preview()
        pull = null
        if (onlySelection) return
        onlySelection = true
        trace("preview only the selection")
        launch { if (onKernel(part, null) { Native.endPreview(it) } != null && shown === part && onlySelection) scene.previewChanged(emptyList()) }
    }
    private fun makePreview(f: Form, part: Part) {
        onlySelection = false
        wanted = true
        if (previewJob?.isActive == true) return
        previewJob = launch { while (wanted && form === f && current === part) { wanted = false; previewOnce(f, part) } }
    }
    private suspend fun previewOnce(f: Form, part: Part) {
        val expressions = f.kind.fields.filter { it is Size && it.shown(f.values) }.associate { it.key to f.values[it.key].orEmpty() }.filter { Form.number(it.value) == null }
        val spec = f.spec()
        val revision = Native.viewRevision(scene.handle)
        val sketch = f.kind == Kind.Sketch
        val (error, results, arrow) = onKernel(part, null) { doc ->
            val error = when {
                f.ready && !sketch -> {
                    val soon = pulling && longest > 60 && (f.kind == Kind.Extrude || f.kind == Kind.Svg) && Native.pulled(doc, f.step, spec, revision) == null
                    val from = SystemClock.uptimeMillis()
                    if (soon) null else Native.apply(doc, f.step, spec, revision, true).also { longest = maxOf(longest, SystemClock.uptimeMillis() - from) }
                }
                else -> { Native.endPreview(doc); null }
            }
            Triple(error, expressions.mapValues { Native.evaluate(doc, it.value) }, if (f.ready && f.kind.pulls) Native.pull(doc) else null)
        } ?: return
        f.results = results
        pull = arrow ?: pull.takeIf { pulling } // else the arrow would be gone from under the finger
        trace("preview ${error ?: "shown"}")
        if (error == null) { preview = Preview(); scene.previewChanged(emptyList()); return }
        val limited = f.kind.limit != null && !wanted && (f.kind != Kind.Extrude || (Form.number(f.values["taper"].orEmpty()) ?: f.results["taper"] ?: 0.0) != 0.0)
        preview = Preview(error, searching = limited)
        if (limited) limitJob = launch { findLimit(f, part, error, revision) } else scene.previewChanged(emptyList())
    }
    /** Which items are in the way, and how large may the value be? */
    private suspend fun findLimit(f: Form, part: Part, error: String, revision: Int) {
        val key = f.kind.limit
        val role = f.kind.roles.firstOrNull()
        val value = key?.let { Form.number(f.values[it].orEmpty()) ?: f.results[it] }
        val ids = Form.ids(f.picks[role?.key])
        val sign = if ((value ?: 0.0) < 0) -1 else 1
        if (role == null || value == null || value.isNaN() || value == 0.0 || value < 0 && f.kind != Kind.Extrude || ids.isEmpty()) { preview = Preview(error); scene.previewChanged(emptyList()); return }
        suspend fun works(items: List<Int>, v: Double): Boolean {
            val spec = f.spec(key to (v * sign).toString(), role.key to items.joinToString(" "))
            return onKernel(part, false) { Native.works(it, f.step, spec, revision) }
        }
        scene.previewChanged(ids)
        if (ids.size in 2..20 && f.kind != Kind.Extrude && f.kind != Kind.Shell) { // which of them are in the way?
            val wrong = ids.filter { !works(listOf(it), value) }
            if (wrong.isNotEmpty()) scene.previewChanged(wrong)
        }
        var good = 0.0
        var bad: Double = kotlin.math.abs(value)
        val asked = bad
        if (f.kind == Kind.Extrude && !works(ids, 1e-3)) { preview = Preview(error); scene.previewChanged(emptyList()); return } // something else is wrong
        /** Finds two neighbours on a grid with so many values for each millimetre: one that works and one that does not. */
        suspend fun closeIn(grid: Double) {
            while (true) {
                val low = kotlin.math.floor(good * grid + 1e-6) + 1
                val high = kotlin.math.ceil(bad * grid - 1e-6) - 1
                if (high < low) return
                val v = kotlin.math.floor((low + high) / 2) / grid
                if (works(ids, v)) good = v else bad = v
            }
        }
        if (f.kind == Kind.Shell) { // walls meet at a few distances only, which the body tells: much sooner than trying all sizes
            val near = 0.01
            val at = onKernel(part, DoubleArray(0)) { Native.shellLimits(it, f.step) }.filter { it <= asked + near / 2 }
            var low = -1
            var high = at.size
            while (high - low > 1) {
                val k = (low + high) / 2
                if (works(ids, at[k] - near)) { low = k; good = at[k] - near } else { high = k; bad = at[k] - near }
            }
            if (low >= 0) preview = Preview(error, searching = true, largest = good)
            if (low >= 0 && good + 2 * near < bad) { if (works(ids, good + 2 * near)) good += 2 * near else bad = good + 2 * near }
        }
        // Mostly somebody enters a round number, which itself is just too much.
        if (f.kind != Kind.Shell && works(ids, bad - Limit.STEP)) good = bad - Limit.STEP
        else if (f.kind == Kind.Shell && good > 0 && bad - good < 0.0201) Unit
        else {
            closeIn(10.0)
            // Some sizes fail although larger ones are possible.
            if (f.kind != Kind.Shell && f.kind != Kind.Extrude) for (k in listOf(1.1, 1.3, 1.6, 2.0, 3.0)) {
                val v = good * k
                if (good <= 0 || v >= asked) break
                if (v > bad && works(ids, v)) { good = v; bad = asked; closeIn(10.0) }
            }
            for (grid in listOf(100.0, 1000.0)) {
                if (grid > 100 && good >= 0.5) break // nobody needs it closer than a hundredth
                if (good > 0) preview = Preview(error, searching = true, largest = sign * good)
                if (f.kind != Kind.Shell && bad < asked && works(ids, bad - Limit.STEP)) { good = bad - Limit.STEP; break }
                closeIn(grid)
            }
        }
        preview = if (good <= 0) Preview(error) else Preview(error, largest = sign * good)
        trace("largest ${preview.largest}")
    }

    // ---- sketches ----------------------------------------------------------------------

    private fun beginIfPicked() {
        val f = form ?: return
        if (f.step >= 0 || !f.ready) return
        val spec = f.spec()
        val revision = Native.viewRevision(scene.handle)
        openSketch(-1) { doc, error -> Native.beginSketch(doc, spec, revision, error) }
    }
    fun editSketch(step: Int) = openSketch(step) { doc, error -> Native.editSketch(doc, step, error) }
    private fun openSketch(step: Int, begin: (Long, Array<String?>) -> Long) {
        val part = current ?: return
        if (!part.canEdit || sketch != null || studio != null) return
        if (step >= 0) closeForm()
        closeMeasure()
        part.busy = true
        launch {
            val error = arrayOfNulls<String>(1)
            val result = onKernel(part, null) { begin(it, error) to Snapshot(it) }
            part.busy = false
            val (opened, after) = result ?: return@launch
            if (opened == 0L) {
                part.say(error[0].orEmpty())
                form?.let { it.active?.let { role -> it.picks[role.key] = emptyList(); use(role) } }
                return@launch
            }
            val on = form.takeIf { step < 0 }
            closeForm(false)
            refresh(part, after)
            sketch = SketchSession(part, step, on)
            scene.contentChanged()
            scene.openSketch(opened, !settings.penMode)
            sketch?.version = scene.sketch?.version ?: 0
            part.say(if (step < 0) "Draw with the tools above, then Finish Sketch" else "Editing ${part.steps[step].label}")
        }
    }
    private fun sketched(changed: Boolean, message: String?) {
        val s = sketch ?: return
        message?.let(s.part::say)
        if (changed) touch(s.part)
    }
    fun finishSketch() { scope.launch { leaveSketch() } }
    /** Puts the drawing into the timeline; false when that was not possible and the sketch is still open. */
    private suspend fun leaveSketch(): Boolean {
        val s = sketch ?: return true
        if (s.finishing) return false
        if (scene.sketch?.tool == Command.Spline.tool) scene.sketchDo(Native.SKETCH_SIZES_DONE) // what has been tapped of it belongs to the drawing
        s.finishing = true
        val state = scene.sketch
        val same = state != null && state.version == s.version
        val drop = if (s.step < 0) state != null && state.items == 0 else same
        val text = scene.drawingText()
        val result = onKernel(s.part, null) { (if (drop) { Native.cancelSketch(it); null } else Native.finishSketch(it, text)) to Snapshot(it) }
        s.finishing = false
        if (result == null || sketch !== s) return true
        val (error, after) = result
        if (error != null) { s.part.say(error); return false }
        sketch = null
        scene.closeSketch()
        if (drop) { refresh(s.part, after); s.part.say(if (s.step < 0) "The empty sketch was left out" else "Sketch unchanged"); scene.contentChanged() }
        else changed(s.part, after, if (s.step < 0) null else "Sketch changed")
        return true
    }
    private fun project(ids: List<Int>) {
        val s = sketch ?: return
        val drawing = arrayOf<String?>(scene.drawingText())
        val revision = Native.viewRevision(scene.handle)
        scope.launch {
            val error = onKernel(s.part, null) { Native.project(it, ids.toIntArray(), revision, drawing) }
            if (sketch !== s) return@launch
            if (error == null) drawing[0]?.let(scene::replaceDrawing) else s.part.say(error)
            if (scene.projecting) scene.select(emptyList())
        }
    }
    /** Backups and files get what is drawn at the moment, too. */
    private suspend fun keepDrawing(part: Part) {
        if (sketch?.part !== part) return
        val text = scene.drawingText()
        onKernel(part, Unit) { Native.draft(it, text) }
    }

    // ---- files -------------------------------------------------------------------

    private val resolver get() = context.contentResolver
    private val library = Library(context.contentResolver)

    suspend fun savedFiles(): List<SavedFile> = withContext(Dispatchers.IO) { runCatching(library::files).getOrDefault(emptyList()) }

    /** Saves what the window is about, into [old] or into a new file. */
    /** Folders elsewhere that the user has given before */
    suspend fun places(): List<Place> = withContext(Dispatchers.IO) { runCatching { Place.all(resolver) }.getOrDefault(emptyList()) }
    suspend fun look(place: Place, folder: String): Place.Content? = withContext(Dispatchers.IO) { place.look(folder) }
    suspend fun makeFolder(place: Place, folder: String, name: String): Boolean = withContext(Dispatchers.IO) { place.makeFolder(folder, name) }
    /** The user has chosen this folder in Android's window; the one for files goes on with it. */
    fun usePlace(tree: Uri) = launch {
        val place = withContext(Dispatchers.IO) { if (keepAccess(tree)) runCatching { Place(resolver, tree) }.getOrNull() else null }
        if (place == null) { problem = "This folder cannot be used. Choose another one."; return@launch }
        files?.place = place
        trace("place ${place.name}")
    }
    fun saveInto(window: FileWindow, folder: String, name: String, old: Uri?) {
        val part = window.part ?: return
        val place = window.place
        launch {
            val uri = old ?: withContext(Dispatchers.IO) { if (place != null) place.create(folder, name) else runCatching { library.create(folder, name) }.getOrNull() }
            if (uri == null) { problem = "Android does not allow a file with this name here. Try another name, or Other Place."; return@launch }
            var done = false
            if (window.output == null) saveNow(part, uri, false) { done = true; if (window.thenClose) close(part) }
            else done = exportNow(part, uri, window.output, window.quality)
            if (!done && old == null) withContext(Dispatchers.IO) { if (place != null) Place.drop(resolver, uri) else library.drop(uri) }
        }
    }

    private fun displayName(uri: Uri): String {
        val name = runCatching {
            resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }
        }.getOrNull()
        return name ?: uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':') ?: "Part"
    }
    private fun keepAccess(uri: Uri): Boolean {
        val both = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        return runCatching { resolver.takePersistableUriPermission(uri, both) }
            .recoverCatching { resolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }.isSuccess
    }
    private suspend fun <T> withTemp(block: suspend (File) -> T): T {
        val temp = File(context.cacheDir, "file-${UUID.randomUUID()}")
        try { return block(temp) } finally { temp.delete() }
    }

    fun addFont(uri: Uri) = launch {
        val name = withContext(Dispatchers.IO) { displayName(uri) }
        val font = withTemp { temp -> withContext(Dispatchers.IO) { runCatching { copy(uri, temp); Letters.add(temp, name) } } }
        font.onFailure { problem = "$name: ${it.message}" }
        font.onSuccess { Letters.added(it); newFont = it; trace("font $it") }
    }

    fun openSvg(uri: Uri) = launch {
        val name = withContext(Dispatchers.IO) { displayName(uri) }
        val file = withTemp { temp -> withContext(Dispatchers.IO) { runCatching { copy(uri, temp); if (temp.length() > 20 shl 20) throw IOException("This SVG is too large."); temp.readBytes() } } }
        val part = current ?: return@launch
        val s = sketch
        if (s == null && !part.canEdit || studio != null) return@launch
        val f = form
        // It lies where the open sketch does, which is finished first, or where a plane is selected
        val picked = if (s != null) s.on?.picks?.get("plane").orEmpty() else if (f != null && f.step >= 0) emptyList() else scene.selected.filter { kindOf(it) == Native.PLANES || kindOf(it) == Native.FACES }.take(1).map(Int::toString)
        val svg = file.getOrElse { problem = "$name: ${it.message ?: "The file cannot be read."}"; return@launch }
        placeSvg(part, name.removeSuffix(".svg").removeSuffix(".SVG"), svg, picked, s)
    }
    /** Opens the window for a drawing; the sketch [s] that is open is finished first. */
    private suspend fun placeSvg(part: Part, name: String, svg: ByteArray, picked: List<String>, s: SketchSession?) {
        closeForm()?.join() // it would withdraw the drawing
        val size = DoubleArray(3)
        val read = onKernel(part, null) { Native.offerSvg(it, svg, name, size) }
        trace("svg $name: ${read ?: "${Format.number(size[0])} x ${Format.number(size[1])}"}")
        if (read != null) { problem = "$name: $read"; return }
        if (s != null && !leaveSketch() || current !== part) { onKernel(part, Unit) { Native.withdraw(it) }; return }
        if (sketch != null || form != null) return
        open(Form(Kind.Svg, offered = true).apply {
            values["width"] = Format.number(size[0])
            s?.on?.values?.get("offset")?.let { values["offset"] = it }
            picks["plane"] = picked
        })
        if (size[2] != 0.0) part.say("The texts of this SVG were left out. Turn them into paths to draw them too.")
    }

    /** [lent]: another app shows its file, and perhaps only this once. */
    fun open(uri: Uri, lent: Boolean = false) = launch {
        parts.toList().firstOrNull { p -> withContext(Dispatchers.IO) { Place.same(resolver, p.uri, uri) } }?.let { select(it); return@launch }
        val (kept, name) = withContext(Dispatchers.IO) { keepAccess(uri) to displayName(uri) }
        current?.say("Opening $name…")
        val error = arrayOfNulls<String>(1)
        val handle = withTemp { temp ->
            // Copied first: a file from the cloud may take long and must not hold up the kernel.
            val copied = withContext(Dispatchers.IO) { runCatching { copy(uri, temp) } }
            copied.exceptionOrNull()?.let { error[0] = it.message; return@withTemp 0L }
            withContext(kernel) { ParcelFileDescriptor.open(temp, ParcelFileDescriptor.MODE_READ_ONLY).use { Native.open(it.fd, error) } }
        }
        if (handle == 0L) {
            current?.say("")
            problem = "$name: ${error[0]}"
            recent.removeAll { it.uri == uri }
            saveRecent()
            return@launch
        }
        val part = add(handle, baseName(name))
        val (native, note) = withContext(kernel) { Native.isNative(handle) to Native.note(handle) }
        if (native) part.uri = uri
        part.say(if (note.isEmpty() || part.isMesh) "Opened $name" else "Opened $name: $note")
        select(part)
        if (part.isMesh) problem = "$name can be viewed, rendered and exported, but not edited. $note"
        if (kept || !lent) remember(uri, name)
    }
    /** The same for a file from Android's picker, after which the parts may still have to be opened again */
    fun insertPicked(uri: Uri, step: Int) = launch { insert(uri, step) }
    /** Puts the bodies of another file into the part in view; with a [step] in place of those that it inserted. */
    fun insert(uri: Uri, step: Int = -1) {
        val part = current ?: return
        if (!part.canEdit || sketch != null || studio != null) return
        val closing = closeForm()
        part.busy = true
        launch {
            closing?.join()
            val name = withContext(Dispatchers.IO) { displayName(uri) }
            part.say("Reading $name…")
            val beside = DoubleArray(1)
            val error = withTemp { temp ->
                val copied = withContext(Dispatchers.IO) { runCatching { copy(uri, temp) } }
                if (copied.isFailure) copied.exceptionOrNull()?.message ?: "The file cannot be opened."
                else onKernel(part, null) { doc -> ParcelFileDescriptor.open(temp, ParcelFileDescriptor.MODE_READ_ONLY).use { Native.offer(doc, it.fd, baseName(name), beside) } }
            }
            part.busy = false
            part.say("")
            if (error != null) { problem = "$name: $error"; return@launch }
            if (current !== part || !part.canEdit || sketch != null || studio != null) { onKernel(part, Unit) { Native.withdraw(it) }; return@launch }
            if (step >= 0) editStep(step, true) else { closeForm()?.join(); open(Form(Kind.Insert, offered = true).apply { values["x"] = Format.number(beside[0]) }) }
        }
    }
    private fun copy(uri: Uri, to: File) {
        val input = try { resolver.openInputStream(uri) } catch (e: Exception) { null }
            ?: throw IOException("The file cannot be opened. It may have been moved or deleted.")
        input.use { from ->
            FileOutputStream(to).use { out ->
                val buffer = ByteArray(65536)
                var total = 0L
                while (true) {
                    val n = from.read(buffer)
                    if (n < 0) break
                    total += n
                    if (total > MAX_FILE) throw IOException("The file is larger than 200 MB.")
                    out.write(buffer, 0, n)
                }
            }
        }
    }

    private suspend fun write(part: Part, uri: Uri, kind: Int, quality: Int = 1): Boolean = withTemp { temp ->
        val sum = make(part, temp, kind, quality)
        sum != 0L && withContext(Dispatchers.IO) { runCatching { deliver(temp, uri, sum) }.getOrDefault(false) }
    }
    /** Writes a file of this [kind] and returns its checksum, or 0. */
    private suspend fun make(part: Part, file: File, kind: Int, quality: Int): Long {
        if (kind != Output.PDF) return onKernel(part, 0L) { writeLocal(it, file, kind, quality) }
        val paper = onKernel(part, null) { Paper.read(it, false) } ?: return 0
        return withContext(Dispatchers.IO) {
            runCatching {
                paper.pdf(file)
                ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY).use { Native.checksum(it.fd) }
            }.getOrDefault(0L)
        }
    }
    private fun writeLocal(handle: Long, file: File, kind: Int, quality: Int = 1): Long = runCatching {
        val mode = ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
        ParcelFileDescriptor.open(file, mode).use { Native.write(handle, it.fd, kind, quality) }
    }.getOrDefault(0L)
    private fun deliver(from: File, uri: Uri, sum: Long): Boolean {
        var regular = false
        (resolver.openFileDescriptor(uri, "wt") ?: return false).use { target ->
            val fd = target.fileDescriptor
            FileInputStream(from).use { it.copyTo(FileOutputStream(fd)) }
            regular = OsConstants.S_ISREG(Os.fstat(fd).st_mode)
            if (regular) { runCatching { Os.ftruncate(fd, from.length()) }; Os.fsync(fd) }
        }
        // Read it back: "Saved" must be true. Cloud storage uploads later, so only for real files.
        return !regular || (resolver.openFileDescriptor(uri, "r") ?: return true).use { Native.checksum(it.fd) } == sum
    }

    /** Saves to the part's own file when there is one; [then] runs only after success. */
    fun save(part: Part, then: () -> Unit = {}) { part.uri?.let { saveTo(part, it, then) } }
    fun saveTo(part: Part, uri: Uri, then: () -> Unit = {}) = launch { saveNow(part, uri, false, then) }
    private suspend fun saveNow(part: Part, uri: Uri, quiet: Boolean, then: () -> Unit) {
        if (!part.canEdit || part !in parts) return
        part.busy = true
        val changes = part.changes
        backup() // a failed write must never cost the only copy
        val drawing = sketch?.part === part
        keepDrawing(part)
        val ok = write(part, uri, if (drawing) Native.BACKUP else Native.TABCAD)
        val whole = onKernel(part, true) { Native.timelineSaved(it) }
        part.busy = false
        if (part !in parts) return
        if (!ok) {
            if (quiet) { part.say("Autosave failed, use Save"); scheduleAutosave(part) } else problem = "The file could not be saved. Your part is still open."
            return
        }
        val name = withContext(Dispatchers.IO) { keepAccess(uri); displayName(uri) }
        part.uri = uri
        part.name = baseName(name)
        part.dirty = part.changes != changes
        part.autosave?.cancel()
        part.autosave = null
        part.say(if (whole) (if (quiet) "Saved automatically" else "Saved") else "Saved, but the timeline is too large for a file")
        remember(uri, name)
        scheduleBackup()
        then()
    }

    /** Saves a changed part to its own file after the time from the settings. */
    private fun scheduleAutosave(part: Part) {
        if (settings.autosave == 0 || part.uri == null || !part.dirty || part.autosave != null) return
        part.autosave = launch {
            delay(settings.autosave * 60_000L)
            while (part.busy) delay(1000)
            part.autosave = null // from here on nothing may cancel it
            val uri = part.uri
            if (uri != null && part.dirty) scope.launch { saveNow(part, uri, true) {} }
        }
    }
    fun autosaveChanged() {
        for (part in parts) { part.autosave?.cancel(); part.autosave = null; scheduleAutosave(part) }
    }

    fun export(part: Part, uri: Uri, output: Output, quality: Int) = launch { exportNow(part, uri, output, quality) }
    private suspend fun exportNow(part: Part, uri: Uri, output: Output, quality: Int): Boolean {
        if (part.busy || part !in parts) return false
        part.busy = true
        val ok = write(part, uri, output.kind, quality)
        part.busy = false
        if (ok) part.say("${output.title} exported") else problem = "The ${output.title} file could not be written."
        return ok
    }
    private fun shareFile(name: String, extension: String): File { // the one of the last time is not needed any more
        val dir = File(context.cacheDir, SHARE_DIR)
        dir.deleteRecursively()
        dir.mkdirs()
        return File(dir, name.map { if (it.isLetterOrDigit() || it in " .-_()") it else '_' }.joinToString("").take(80).trim('.', ' ').ifEmpty { "part" } + extension)
    }
    /** Makes a file for another app; [then] gets it. */
    fun share(part: Part, output: Output, quality: Int, name: String, then: (File) -> Unit) = launch {
        if (part.busy || part !in parts) return@launch
        part.busy = true
        val file = withContext(Dispatchers.IO) { shareFile(name, output.extension) }
        val ok = make(part, file, output.kind, quality) != 0L
        part.busy = false
        if (ok) then(file) else problem = "The ${output.title} file could not be written."
    }
    suspend fun printCheck(part: Part, quality: Int): PrintCheck? = onKernel(part, null) { h -> Native.printCheck(h, quality).let { PrintCheck(it[0].toInt(), it[1].toInt(), it[2], it.drop(3)) } }

    private fun remember(uri: Uri, name: String) {
        recent.removeAll { it.uri == uri }
        recent.add(0, Recent(uri, name))
        while (recent.size > 8) recent.removeAt(recent.size - 1)
        saveRecent()
    }
    private fun saveRecent() {
        val text = JSONArray(recent.map { JSONObject().put("uri", it.uri.toString()).put("name", it.name) }).toString()
        scope.launch(Dispatchers.IO) { runCatching { replace(recentFile, text) } }
    }

    // ---- automatic backup ----------------------------------------------------------

    private fun replace(file: File, text: String) {
        val next = File(file.path + ".new")
        FileOutputStream(next).use { it.write(text.toByteArray()); it.fd.sync() }
        if (!next.renameTo(file)) throw IOException("rename")
    }

    private fun scheduleBackup() {
        backupJob?.cancel()
        backupJob = launch { delay(2000); scope.launch { backup() } } // once started it is not cancelled
    }
    fun backupNow() { backupJob?.cancel(); launch { backup() } }

    private suspend fun backup() = backupLock.withLock {
        val tabs = JSONArray()
        for (part in parts.toList()) {
            val changes = part.changes
            if (part.backedUp != changes) {
                keepDrawing(part)
                val done = onKernel(part, false) {
                    sessionDir.mkdirs()
                    val next = File(sessionDir, part.id + ".new")
                    writeLocal(it, next, Native.BACKUP) != 0L && next.renameTo(File(sessionDir, part.id))
                }
                if (done) part.backedUp = changes else if (part.backedUp < 0) continue
            }
            tabs.put(JSONObject().put("id", part.id).put("name", part.name).put("uri", part.uri?.toString() ?: "").put("dirty", part.dirty))
        }
        val text = JSONObject().put("tabs", tabs).put("current", current?.id ?: "").toString()
        withContext(Dispatchers.IO) { runCatching { replace(sessionFile, text) } }
        Unit
    }

    /** How many starts in a row died while opening the last parts. */
    private fun unfinishedStarts(): Int {
        if (!startMark.exists()) return 0
        val before = runCatching { startMark.readText().toInt() }.getOrDefault(0)
        val began = startMark.lastModified()
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return before + 1 // nobody knows why it ended
        val end = runCatching {
            context.getSystemService(ActivityManager::class.java).getHistoricalProcessExitReasons(null, 0, 1).firstOrNull()
        }.getOrNull() ?: return before + 1
        // Closing the app soon after the start is no failure; closing it after a long wait may be one.
        val justClosed = end.timestamp < began || (end.reason in CLOSED && end.timestamp - began < 15_000)
        return if (justClosed) before else before + 1
    }

    private suspend fun restore() {
        val unfinished = withContext(Dispatchers.IO) { unfinishedStarts() }
        trace("unfinished starts $unfinished")
        if (unfinished >= 3) {
            val answer = CompletableDeferred<Boolean>()
            reopen = answer
            val again = answer.await()
            reopen = null
            if (!again) withContext(Dispatchers.IO) {
                asideDir.deleteRecursively()
                sessionDir.renameTo(asideDir)
                sessionFile.delete()
            }
        }
        val session = withContext(Dispatchers.IO) {
            runCatching { startMark.writeText("$unfinished") }
            runCatching {
                val a = JSONArray(recentFile.readText())
                List(a.length()) { a.getJSONObject(it) }.map { Recent(Uri.parse(it.getString("uri")), it.getString("name")) }
            }.getOrNull()?.let { list -> withContext(Dispatchers.Main) { recent += list } }
            runCatching { JSONObject(sessionFile.readText()) }.getOrDefault(JSONObject())
        }
        val tabs = session.optJSONArray("tabs") ?: JSONArray()
        for (i in 0 until tabs.length()) {
            val t = tabs.getJSONObject(i)
            val id = runCatching { UUID.fromString(t.getString("id")).toString() }.getOrNull() ?: continue // never a path
            val handle = withContext(kernel) {
                runCatching {
                    ParcelFileDescriptor.open(File(sessionDir, id), ParcelFileDescriptor.MODE_READ_ONLY).use { Native.open(it.fd, arrayOfNulls(1)) }
                }.getOrDefault(0L)
            }
            if (handle == 0L) { // never delete what could not be read, and say so
                val name = t.optString("name", "Part")
                withContext(Dispatchers.IO) { asideDir.mkdirs(); File(sessionDir, id).renameTo(File(asideDir, id)) }
                trace("not restored $name")
                problem = "$name could not be reopened from the backup."
                continue
            }
            withContext(kernel) { Native.setActive(handle, false) } // only the visible part keeps its triangles
            val part = add(handle, t.optString("name", "Part"), id)
            part.uri = t.optString("uri").takeIf { it.isNotEmpty() }?.let(Uri::parse)
            part.dirty = t.optBoolean("dirty")
            part.backedUp = part.changes
            scheduleAutosave(part)
            trace("restored ${part.name} dirty ${part.dirty}")
        }
        val kept = parts.map { it.id }.toSet()
        withContext(kernel) { sessionDir.listFiles()?.filter { it.name !in kept }?.forEach { it.delete() } }
        val first = parts.firstOrNull { it.id == session.optString("current") } ?: parts.firstOrNull()
        if (first != null) onKernel(first, null) { Native.setActive(it, true) }
        withContext(kernel) { startMark.delete() }
        if (first != null) select(first) else createNow("Untitled", "Start with Create Sketch or Box", Native::newFile)
    }

    private companion object {
        const val MAX_FILE = 200L shl 20
        const val PICTURE_SIZE = 3000 // pixels of the longer side
        @get:RequiresApi(Build.VERSION_CODES.R)
        val CLOSED get() = setOf(
            ApplicationExitInfo.REASON_USER_REQUESTED, ApplicationExitInfo.REASON_USER_STOPPED,
            ApplicationExitInfo.REASON_PACKAGE_STATE_CHANGE, ApplicationExitInfo.REASON_PACKAGE_UPDATED,
        )
        fun baseName(name: String): String {
            val ext = READABLE.firstOrNull { name.endsWith(it, ignoreCase = true) } ?: return name
            return name.dropLast(ext.length).ifEmpty { name }
        }
    }
}

/** Largest possible values. They are kept in full: 1.999999, not 2 and not 1.9. */
object Limit {
    const val STEP = 1e-6
    fun below(v: Double): Double = java.math.BigDecimal(v + STEP / 1000).setScale(6, java.math.RoundingMode.FLOOR).toDouble()
    fun text(v: Double): String = java.math.BigDecimal(v).setScale(6, java.math.RoundingMode.HALF_UP).stripTrailingZeros().toPlainString()
    /** For reading: 1.999999 is shown as 1.99… */
    fun shown(v: Double): String = text(v).let { if (it.endsWith("9999")) it.trimEnd('9').let { start -> if (start.endsWith(".")) start + "99…" else start + "9…" } else Format.number(v) }
}
object Format {
    fun number(v: Double): String = java.math.BigDecimal(v).setScale(3, java.math.RoundingMode.HALF_UP).stripTrailingZeros().toPlainString()
}
