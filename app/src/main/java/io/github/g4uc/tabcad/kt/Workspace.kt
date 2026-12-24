package io.github.g4uc.tabcad.kt

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import android.system.Os
import android.system.OsConstants
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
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

/** One step of the timeline. */
class StepInfo(val kind: String, val suppressed: Boolean, val visible: Boolean, val error: String, val label: String) {
    val isSketch get() = kind == Kind.Sketch.id
}
/** A line of the browser. [step] is where a sketch is in the timeline. */
class BrowserItem(val kind: String, val id: String, val depth: Int, val visible: Boolean, val step: Int, val name: String)
/** What Measure found: labels with their values, titles without one, and lines for the view. */
class Measured(answer: Array<String>) {
    val rows = answer.filter { !it.startsWith("@") }.map { it.split('\t', limit = 2).let { r -> r[0] to r[1] } }
    val lines = answer.filter { it.startsWith("@") }.map { it.drop(2).split(' ').map(String::toDouble).toDoubleArray() }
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

/** The window for files: opens one, or saves [part] with this [output] (null = the part itself). */
class FileWindow(val part: Part?, val output: Output? = null, val quality: Int = 1, val thenClose: Boolean = false) {
    val saves get() = part != null
    val extension get() = output?.extension ?: PART_EXTENSION
}
const val PART_EXTENSION = ".tabcad"

/** How the open command would end; with an [error] it cannot be done like this. */
class Preview(val error: String? = null, val searching: Boolean = false, val largest: Double? = null) { val failed get() = error != null }

/** The part whose sketch is open. [step] is the edited one, or -1; [version] is the drawing it began with. */
class SketchSession(val part: Part, val step: Int) { var version = -1; var finishing = false }

class Recent(val uri: Uri, val name: String)

/** Files that other programs read. [kind] is that of Native.write(), except for PDF, which Android writes. */
enum class Output(val title: String, val extension: String, val kind: Int, val type: String) {
    ThreeMf("3MF", ".3mf", Native.THREE_MF, "model/3mf"), Stl("STL", ".stl", Native.STL, "model/stl"), Obj("OBJ", ".obj", Native.OBJ, "model/obj"),
    Pdf("PDF", ".pdf", -1, "application/pdf"), Dxf("DXF", ".dxf", Native.DXF, "image/vnd.dxf");
    companion object { const val PDF = -1; val PRINT = listOf(ThreeMf, Stl, Obj) }
}
/** What a 3D printer will get; [open] edges have a hole beside them. */
class PrintCheck(val triangles: Int, val open: Int, val volume: Double, val size: List<Double>)
const val SHARE_DIR = "share"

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
    var exportOpen by mutableStateOf(false)
    var files by mutableStateOf<FileWindow?>(null)
    var preview by mutableStateOf(Preview())
        private set
    /** Where the arrow of the open command starts, and its direction */
    var pull by mutableStateOf<DoubleArray?>(null)
    /** The window of Section Analysis is open; the section itself belongs to the part. */
    var sectioning by mutableStateOf(false); private set
    /** The window of Measure is open. */
    var measuring by mutableStateOf(false); private set
    var measured by mutableStateOf<Measured?>(null); private set
    private var measureJob: Job? = null
        private set
    /** Set while the start waits for an answer: open the last parts again (true) or start without them? */
    var reopen by mutableStateOf<CompletableDeferred<Boolean>?>(null)
        private set
    val recent = mutableStateListOf<Recent>()

    private val scope = MainScope()
    private val kernel = Executors.newSingleThreadExecutor { Thread(null, it, "kernel", 16L shl 20) }.asCoroutineDispatcher()
    private val sessionDir = File(context.filesDir, "session")
    private val asideDir = File(context.filesDir, "session-damaged")
    private val sessionFile = File(context.filesDir, "session.json")
    private val recentFile = File(context.filesDir, "recent.json")
    private val startMark = File(context.filesDir, "starting")
    private val backupLock = Mutex()
    private var backupJob: Job? = null
    private var previewJob: Job? = null
    private var shown: Part? = null
    private val restored = scope.launch { restore() }

    init {
        scene.onSelect = ::picked
        scene.onSketch = ::sketched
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
        val browser = Native.browser(handle).map { line -> line.split('\t', limit = 6).let { BrowserItem(it[0], it[1], it[2].toInt(), it[3] == "1", it[4].toInt(), it[5]) } }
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
        closeDrawing()
        current = part
        trace("tabs ${parts.size} current ${part.name}")
        scope.launch {
            val (error, now) = onKernel(part, null) { Native.setActive(it, true) to Snapshot(it) } ?: return@launch
            if (part !in parts) return@launch
            if (current !== part) { rest(part); return@launch } // another tab was tapped meanwhile
            error?.let(part::say)
            scene.show(Native.scene(part.handle))
            scene.setSection(part.section)
            refresh(part, now)
            val old = shown
            shown = part
            if (old != null && old !== part && old in parts) rest(old)
        }
        scheduleBackup()
    }
    private suspend fun rest(part: Part) { onKernel(part, null) { if (part === current) null else Native.setActive(it, false) } }

    fun newFile() = create("Untitled", "New file", Native::newFile)
    fun newTestPart() = create("Test part", "Select an edge, then use Fillet", Native::newTestPart)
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
        if (current === part) { closeMeasure(); form = null; previewJob?.cancel(); resetPicking() }
        if (sheet?.part === part) closeDrawing()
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
        refresh(part, after)
        touch(part)
        part.say(if (more) "$wrong step${if (wrong == 1) "" else "s"} in the timeline cannot be done any more" else done ?: part.steps[part.step].label)
        if (shown === part) scene.contentChanged()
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
    fun undo() { if (sketch != null) scene.sketchDo(Native.SKETCH_UNDO) else history(Native.UNDO, 0, "Undone") }
    fun redo() { if (sketch != null) scene.sketchDo(Native.SKETCH_REDO) else history(Native.REDO, 0, "Redone") }
    fun goTo(step: Int) {
        val part = current ?: return
        if (step == part.step || step !in part.steps.indices) return
        history(Native.GO_TO, step, "Showing ${part.steps[step].let { if (it.kind == "new") "the empty part" else it.label }}")
    }
    fun delete(step: Int) = history(Native.DELETE, step, "Step deleted")
    fun suppress(step: Int, on: Boolean) = history(if (on) Native.SUPPRESS else Native.BRING_BACK, step, if (on) "Step suppressed" else "Step is back")
    fun showSketch(step: Int, on: Boolean) = history(if (on) Native.SHOW else Native.HIDE, step, if (on) "Sketch shown" else "Sketch hidden")

    /** Folders, names and hidden bodies; see Document::arrange() in C++. */
    fun arrange(command: String, done: String) {
        val part = current ?: return
        if (form != null) closeForm()
        change(part, done) { Native.arrange(it, command) }
        trace("arrange $command")
    }
    fun showItem(item: BrowserItem) {
        if (item.kind == "sketch") showSketch(item.step, !item.visible)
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
        if (!part.canEdit || !part.hasBody || sketch != null || sheet != null) return
        val closing = closeForm()
        sheet = Sheet(part)
        scene.covered = true
        launch {
            closing?.join()
            if (!part.hasDrawing) part.say("Drawing created")
            draw("open ${LocalDate.now()}|${part.name}")
        }
    }
    fun closeDrawing() {
        if (sheet == null) return
        sheet = null
        scene.covered = false
    }
    /** What the dimension tool would take there; x, y ... on the paper. Only the last place counts. */
    suspend fun edgeNear(s: Sheet, x: Float, y: Float, reach: Float): FloatArray? = onKernel(s.part, null) { Native.edgeNear(it, x, y, reach) }
    /** Sends a command of Document::draw(), or null to only look at the paper again. */
    fun draw(command: String?) {
        val s = sheet ?: return
        launch {
            val (error, paper, after) = onKernel(s.part, null) { h -> Triple(command?.let { Native.draw(h, it.replace('\n', ' ')) }, Paper.read(h, true), Snapshot(h)) } ?: return@launch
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

    // ---- measuring -------------------------------------------------------------------

    fun openMeasure() {
        val part = current ?: return
        if (measuring || sketch != null || sheet != null || part.busy) return
        val picked = scene.selected
        val closing = closeForm()
        launch {
            closing?.join()
            if (part !== current || form != null || sketch != null) return@launch
            measuring = true
            measured = null
            scene.watched = true
            scene.pickable(Native.ALL or Native.POINTS, adding = true)
            if (closing == null && picked.isNotEmpty()) measure(picked)
        }
    }
    fun closeMeasure() {
        closeSection()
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
                    if (part.section == null) cutAlong("XZ")
                    sectioning = true
                    scene.pickable(Native.FACES)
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
        cutInMiddle(plane, n, 0f)
    }
    private fun cutInMiddle(plane: String, n: FloatArray, base: Float) {
        val eye = scene.towardsEye()
        val section = Section(plane, n[0], n[1], n[2], base, 0f, n[0] * eye[0] + n[1] * eye[1] + n[2] * eye[2] < 0)
        val reach = scene.reach(section)
        cut(section.copy(offset = Format.number(((reach.start + reach.endInclusive) / 2).toDouble()).toFloatOrNull() ?: 0f))
    }
    private fun cutAlongFace(id: Int) {
        val part = current ?: return
        val revision = Native.viewRevision(scene.handle)
        launch {
            val face = onKernel(part, null) { Native.facePlane(it, id, revision) }
            if (!sectioning || part !== current) return@launch
            scene.select(emptyList())
            if (face == null) part.say("A section needs a flat face") else cutInMiddle("Face", face, face[3])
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
            start(part, kind, onKernel(part, null) { Native.areaIds(it, step, areas) }?.toList().orEmpty())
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
        }
        open(next)
        if (kind == Kind.Sketch) beginIfPicked() else advance()
    }
    /** Opens the window of a step; the view shows the part as it was before that step. */
    fun editStep(step: Int) {
        val part = current ?: return
        val kind = Kind.of(part.steps.getOrNull(step)?.kind ?: return) ?: return
        if (!part.canEdit || sketch != null) return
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
            open(Form(kind, step).apply { read(answer.second) })
        }
    }
    private fun open(next: Form) {
        closeMeasure()
        form = next
        preview = Preview()
        pull = null
        scene.watched = next.kind.pulls
        trace("form ${next.kind.id} ${next.step}")
        use(next.active)
    }
    /** Taps in the view go into this field from now on. */
    fun use(role: Role?) {
        val f = form ?: return
        f.active = role
        scene.pickable(role?.kinds ?: 0, role?.adds == true)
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
        else -> Native.FACES
    }
    private fun picked(ids: List<Int>) {
        if (scene.projecting) { if (ids.isNotEmpty()) project(ids); return }
        if (measuring) { measure(ids); return }
        if (sectioning) { ids.lastOrNull()?.let(::cutAlongFace); return }
        val f = form ?: return
        val role = f.active ?: return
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
        f.kind.roles.firstOrNull { !it.optional && f.picks[it.key].isNullOrEmpty() }?.let(::use)
    }

    fun confirm() {
        val f = form ?: return
        val part = current ?: return
        if (!f.ready || preview.failed) return
        if (f.kind == Kind.Sketch && f.step < 0) { beginIfPicked(); return }
        val spec = f.spec()
        val revision = Native.viewRevision(scene.handle)
        previewJob?.cancel()
        change(part, if (f.step < 0) null else "${f.kind.title} changed") { Native.apply(it, f.step, spec, revision, false) }
    }
    /** Closes the window; with [undone] the part looks as if nothing had happened. */
    fun closeForm(undone: Boolean = true): Job? {
        val f = form ?: return null
        form = null
        pull = null
        scene.watched = false
        previewJob?.cancel()
        preview = Preview()
        resetPicking()
        val part = current ?: return null
        if (!undone) return null
        scene.select(emptyList())
        return scope.launch {
            val after = onKernel(part, null) { Native.endPreview(it); if (f.step >= 0) { Native.endEdit(it); Snapshot(it) } else null }
            if (after != null) refresh(part, after)
            if (shown === part) { if (f.step >= 0) scene.contentChanged() else scene.previewChanged(emptyList()) }
        }
    }
    private fun resetPicking() = scene.pickable(Native.ALL)

    /** Only the newest values count: a waiting preview is dropped, a running one is not shown any more. */
    fun showPreview() {
        val f = form ?: return
        val part = current ?: return
        previewJob?.cancel()
        previewJob = launch {
            val expressions = f.kind.fields.filter { it is Size && it.shown(f.values) }.associate { it.key to f.values[it.key].orEmpty() }.filter { Form.number(it.value) == null }
            val spec = f.spec()
            val revision = Native.viewRevision(scene.handle)
            val sketch = f.kind == Kind.Sketch
            val result = onKernel(part, null) { doc ->
                val error = when {
                    f.ready && !sketch -> Native.apply(doc, f.step, spec, revision, true)
                    else -> { Native.endPreview(doc); null }
                }
                Triple(error, expressions.mapValues { Native.evaluate(doc, it.value) }, if (f.ready && f.kind.pulls) Native.pull(doc) else null)
            } ?: return@launch
            val (error, results, arrow) = result
            f.results = results
            pull = arrow
            trace("preview ${error ?: "shown"}")
            if (error == null) { preview = Preview(); scene.previewChanged(emptyList()); return@launch }
            preview = Preview(error, searching = f.kind.limit != null)
            findLimit(f, part, error, revision)
        }
    }
    /** Which items are in the way, and how large may the value be? */
    private suspend fun findLimit(f: Form, part: Part, error: String, revision: Int) {
        val key = f.kind.limit
        val role = f.kind.roles.firstOrNull()
        val value = key?.let { Form.number(f.values[it].orEmpty()) ?: f.results[it] }
        val ids = Form.ids(f.picks[role?.key])
        if (role == null || value == null || value.isNaN() || value <= 0 || ids.isEmpty()) { preview = Preview(error); scene.previewChanged(emptyList()); return }
        suspend fun works(items: List<Int>, v: Double): Boolean {
            val spec = f.spec(key to v.toString(), role.key to items.joinToString(" "))
            return onKernel(part, false) { Native.works(it, f.step, spec, revision) }
        }
        scene.previewChanged(ids)
        if (ids.size in 2..20) { // which of them are in the way?
            val wrong = ids.filter { !works(listOf(it), value) }
            if (wrong.isNotEmpty()) scene.previewChanged(wrong)
        }
        var good = 0.0
        var bad: Double = value
        suspend fun closeIn(gap: (Double) -> Double, most: Int) {
            var tries = 0
            while (bad - good > gap(bad) && ++tries <= most) { val v = (good + bad) / 2; if (works(ids, v)) good = v else bad = v }
        }
        closeIn({ maxOf(0.02, it * 0.01) }, 18)
        // Some sizes fail although larger ones are possible.
        for (k in listOf(1.1, 1.3, 1.6, 2.0, 3.0)) {
            val v = good * k
            if (good <= 0 || v >= value) break
            if (v > bad && works(ids, v)) { good = v; bad = value; closeIn({ maxOf(0.02, it * 0.01) }, 18) }
        }
        if (good <= 0) { preview = Preview(error); return }
        preview = Preview(error, searching = true, largest = Limit.below(good))
        // The limit is mostly a round number, which itself may be just too much.
        for (unit in listOf(1.0, 10.0, 100.0)) {
            val round = kotlin.math.floor(bad * unit + 1e-9) / unit
            if (round <= good) continue
            if (round < bad && works(ids, round)) { good = round; continue }
            bad = minOf(bad, round)
            if (works(ids, round - Limit.STEP)) { good = round - Limit.STEP; break }
        }
        closeIn({ 2 * Limit.STEP }, 24)
        preview = Preview(error, largest = Limit.below(good).takeIf { it == good || works(ids, it) } ?: good)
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
        if (!part.canEdit || sketch != null) return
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
            closeForm(false)
            refresh(part, after)
            sketch = SketchSession(part, step)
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
    fun saveInto(window: FileWindow, folder: String, name: String, old: Uri?) {
        val part = window.part ?: return
        launch {
            val uri = old ?: withContext(Dispatchers.IO) { runCatching { library.create(folder, name) }.getOrNull() }
            if (uri == null) { problem = "Android does not allow a file with this name here. Try another name, or Other Place."; return@launch }
            var done = false
            if (window.output == null) saveNow(part, uri, false) { done = true; if (window.thenClose) close(part) }
            else done = exportNow(part, uri, window.output, window.quality)
            if (!done && old == null) withContext(Dispatchers.IO) { library.drop(uri) }
        }
    }

    private fun displayName(uri: Uri): String {
        val name = runCatching {
            resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }
        }.getOrNull()
        return name ?: uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':') ?: "Part"
    }
    private fun keepAccess(uri: Uri) {
        val both = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        runCatching { resolver.takePersistableUriPermission(uri, both) }
            .recoverCatching { resolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
    }
    private suspend fun <T> withTemp(block: suspend (File) -> T): T {
        val temp = File(context.cacheDir, "file-${UUID.randomUUID()}")
        try { return block(temp) } finally { temp.delete() }
    }

    fun open(uri: Uri) = launch {
        parts.firstOrNull { it.uri == uri }?.let { select(it); return@launch }
        val name = withContext(Dispatchers.IO) { keepAccess(uri); displayName(uri) }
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
        if (withContext(kernel) { Native.isNative(handle) }) part.uri = uri
        part.say(if (part.isMesh) "STL opened for viewing. Meshes cannot be edited yet." else "Opened $name")
        select(part)
        remember(uri, name)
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
    /** Makes a file for another app; [then] gets it. */
    fun share(part: Part, output: Output, quality: Int, then: (File) -> Unit) = launch {
        if (part.busy || part !in parts) return@launch
        part.busy = true
        val file = withContext(Dispatchers.IO) { // the one of the last time is not needed any more
            val dir = File(context.cacheDir, SHARE_DIR)
            dir.deleteRecursively()
            dir.mkdirs()
            File(dir, part.name.map { if (it.isLetterOrDigit() || it in " .-_()") it else '_' }.joinToString("").take(80).trim('.', ' ').ifEmpty { "part" } + output.extension)
        }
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
        if (first != null) select(first) else createNow("Test part", "Select an edge, then use Fillet", Native::newTestPart)
    }

    private companion object {
        const val MAX_FILE = 200L shl 20
        val CLOSED = setOf(
            ApplicationExitInfo.REASON_USER_REQUESTED, ApplicationExitInfo.REASON_USER_STOPPED,
            ApplicationExitInfo.REASON_PACKAGE_STATE_CHANGE, ApplicationExitInfo.REASON_PACKAGE_UPDATED,
        )
        fun baseName(name: String): String {
            val ext = listOf(".tabcad", ".brep", ".stl").firstOrNull { name.endsWith(it, ignoreCase = true) } ?: return name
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
