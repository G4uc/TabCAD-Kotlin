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
import java.util.UUID
import java.util.concurrent.Executors

/** One open part as the UI sees it. The model itself is in C++. */
class Part(val handle: Long, name: String, val id: String = UUID.randomUUID().toString()) {
    var name by mutableStateOf(name)
    var uri by mutableStateOf<Uri?>(null)
    var dirty by mutableStateOf(false)
    var busy by mutableStateOf(false)
    var isMesh by mutableStateOf(false)
    var hasBody by mutableStateOf(true)
    var labels by mutableStateOf(emptyList<String>())
    var step by mutableIntStateOf(0)
    var message by mutableStateOf("")
        private set
    var changes = 0
    var backedUp = -1
    var autosave: Job? = null
    var closed = false // kernel thread only
    val canUndo get() = !busy && step > 0
    val canRedo get() = !busy && step < labels.size - 1
    val canEdit get() = !busy && !isMesh
    fun say(text: String) { message = text; trace("message $text") }
}

/** How the open command would end; [failed] means that it cannot be done with this value. */
class Preview(val failed: Boolean = false, val searching: Boolean = false, val largest: Double? = null)

class Recent(val uri: Uri, val name: String)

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
    var command by mutableStateOf<Command?>(null)
        private set
    var preview by mutableStateOf(Preview())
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
        val labels = Native.labels(handle).toList()
        val step = Native.step(handle)
        val isMesh = Native.isMesh(handle)
        val hasBody = Native.hasBody(handle)
    }
    private fun refresh(part: Part, s: Snapshot) { part.labels = s.labels; part.step = s.step; part.isMesh = s.isMesh; part.hasBody = s.hasBody }

    fun select(part: Part) {
        if (part === current) return
        closeCommand()
        current = part
        trace("tabs ${parts.size} current ${part.name}")
        scope.launch {
            val error = onKernel(part, null) { Native.setActive(it, true) }
            if (part !in parts) return@launch
            if (current !== part) { rest(part); return@launch } // another tab was tapped meanwhile
            error?.let(part::say)
            scene.show(Native.scene(part.handle))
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
        parts.removeAt(index)
        scope.launch(kernel) { part.closed = true; Native.free(part.handle); File(sessionDir, part.id).delete() }
        if (shown === part) shown = null
        part.autosave?.cancel()
        if (parts.isEmpty()) newFile()
        else if (current === part) select(parts[index.coerceAtMost(parts.size - 1)])
        scheduleBackup()
    }

    // ---- modelling ---------------------------------------------------------------

    private fun edit(part: Part, done: String, change: (Long) -> String?) {
        if (!part.canEdit) return
        part.busy = true
        launch {
            val result = onKernel(part, null) { change(it) to Snapshot(it) }
            part.busy = false
            val (error, after) = result ?: return@launch
            if (error != null) { part.say(error); return@launch }
            refresh(part, after)
            part.dirty = true
            part.changes++
            part.say(done)
            if (shown === part) scene.contentChanged()
            closeCommand()
            scheduleBackup()
            scheduleAutosave(part)
        }
    }
    fun fillet(radius: Double) {
        val ids = scene.selected.toIntArray()
        val revision = Native.viewRevision(scene.handle)
        edit(current ?: return, "Fillet ${Format.number(radius)} mm applied") { Native.fillet(it, ids, revision, radius, false) }
    }
    fun box(length: Double, width: Double, height: Double) =
        current?.let { edit(it, "Box created") { doc -> Native.box(doc, length, width, height, false) } }
    fun goTo(step: Int, message: String? = null) {
        val part = current ?: return
        if (step == part.step || step !in part.labels.indices) return
        edit(part, message ?: "Showing ${part.labels[step]}") { Native.goTo(it, step) }
    }
    fun undo() { current?.let { goTo(it.step - 1, "Undone") } }
    fun redo() { current?.let { goTo(it.step + 1, "Redone") } }

    // ---- commands with a preview ---------------------------------------------------

    fun start(command: Command) { if (command.enabled(this)) this.command = command }
    fun closeCommand() {
        if (command == null) return
        command = null
        endPreview()
    }
    fun endPreview() {
        previewJob?.cancel()
        preview = Preview()
        val part = current ?: return
        scope.launch {
            onKernel(part, Unit) { Native.endPreview(it) }
            if (shown === part) scene.previewChanged(emptyList())
        }
    }

    /** Only the newest value counts: a waiting one is dropped, a running one is not shown any more. */
    private fun startPreview(show: (Long) -> String?, whenFailed: suspend (Part) -> Unit) {
        val part = current ?: return
        previewJob?.cancel()
        previewJob = launch {
            val error = onKernel(part, null) { show(it) }
            trace("preview ${error ?: "shown"}")
            if (error == null) { preview = Preview(); scene.previewChanged(emptyList()) } else whenFailed(part)
        }
    }
    fun previewBox(length: Double, width: Double, height: Double) =
        startPreview({ Native.box(it, length, width, height, true) }) { preview = Preview(failed = true) }

    fun previewFillet(radius: Double) {
        val ids = scene.selected.toIntArray()
        val revision = Native.viewRevision(scene.handle)
        startPreview({ Native.fillet(it, ids, revision, radius, true) }) { part ->
            suspend fun works(items: IntArray, r: Double) = onKernel(part, false) { Native.filletWorks(it, items, revision, r) }
            preview = Preview(failed = true, searching = true)
            scene.previewChanged(ids.toList())
            if (ids.size in 2..20) { // which of them are in the way?
                val wrong = ids.filter { !works(intArrayOf(it), radius) }
                if (wrong.isNotEmpty()) scene.previewChanged(wrong)
            }
            var good = 0.0
            var bad = radius
            var tries = 0
            while (bad - good > maxOf(0.02, bad * 0.01) && ++tries <= 18) { val r = (good + bad) / 2; if (works(ids, r)) good = r else bad = r }
            val unit = if (good >= 1) 10.0 else 100.0
            val round = kotlin.math.floor(good * unit) / unit
            preview = Preview(failed = true, largest = if (round > 0 && works(ids, round)) round else good.takeIf { it > 0 })
            trace("largest ${preview.largest}")
        }
    }

    // ---- files -------------------------------------------------------------------

    private val resolver get() = context.contentResolver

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

    private suspend fun write(part: Part, uri: Uri, kind: Int): Boolean = withTemp { temp ->
        val sum = onKernel(part, 0L) { writeLocal(it, temp, kind) }
        sum != 0L && withContext(Dispatchers.IO) { runCatching { deliver(temp, uri, sum) }.getOrDefault(false) }
    }
    private fun writeLocal(handle: Long, file: File, kind: Int): Long = runCatching {
        val mode = ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
        ParcelFileDescriptor.open(file, mode).use { Native.write(handle, it.fd, kind) }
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
        val ok = write(part, uri, Native.TABCAD)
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

    fun exportStl(part: Part, uri: Uri) = launch {
        if (part.busy || part !in parts) return@launch
        part.busy = true
        val ok = write(part, uri, Native.STL)
        part.busy = false
        if (ok) part.say("STL exported") else problem = "The STL file could not be written."
    }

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

object Format {
    fun number(v: Double): String = java.math.BigDecimal(v).setScale(3, java.math.RoundingMode.HALF_UP).stripTrailingZeros().toPlainString()
}
