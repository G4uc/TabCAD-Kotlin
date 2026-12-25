package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import io.github.g4uc.tabcad.kt.FileWindow
import io.github.g4uc.tabcad.kt.Library
import io.github.g4uc.tabcad.kt.Place
import io.github.g4uc.tabcad.kt.READABLE
import io.github.g4uc.tabcad.kt.SavedFile
import io.github.g4uc.tabcad.kt.Workspace
import java.text.DateFormat
import java.util.Date
import kotlinx.coroutines.launch

/** Saves and opens files inside the app: in Documents/TabCAD, or in a folder elsewhere that the user has chosen. */
@Composable
fun FilesWindow(work: Workspace, actions: Actions) {
    val window = work.files ?: return
    key(window) { FilesWindow(work, actions, window) }
}

@Composable
private fun FilesWindow(work: Workspace, actions: Actions, window: FileWindow) {
    val c = LocalPalette.current
    val shape = RoundedCornerShape(6.dp)
    val close = { work.files = null }
    val scope = rememberCoroutineScope()
    val place = window.place
    var files by remember(place) { mutableStateOf<List<SavedFile>?>(null) } // of a place only those in the folder
    var folder by remember(place) { mutableStateOf("") }
    var inside by remember(place) { mutableStateOf(emptyList<String>()) } // the folders there
    var places by remember { mutableStateOf(emptyList<Place>()) }
    val made = remember { mutableStateListOf<String>() } // folders that have no file yet
    var name by remember { mutableStateOf(window.name) }
    var naming by remember { mutableStateOf<String?>(null) } // the name of a new folder, while it is entered
    LaunchedEffect(place) { places = work.places() }
    LaunchedEffect(place, if (place == null) "" else folder) {
        if (place == null) { files = work.savedFiles(); return@LaunchedEffect }
        files = null
        val found = work.look(place, folder)
        if (found == null) { window.place = null; work.current?.say("${place.name} cannot be read any more") }
        else { files = found.files; inside = found.folders }
    }

    val clean = Library.clean(name.removeSuffix(window.extension))
    val full = clean + window.extension
    val here = files.orEmpty().filter { it.folder == folder && if (window.saves) it.name.endsWith(window.extension, true) else READABLE.any { e -> it.name.endsWith(e, true) } }
    val folders = if (place != null) inside.takeIf { files != null }.orEmpty().distinct().sortedBy { it.lowercase() } else (files.orEmpty().map { it.folder } + made).filter { it.startsWith(folder) && it.length > folder.length }.map { it.removePrefix(folder).substringBefore('/') }.distinct().sortedBy { it.lowercase() }
    val old = here.firstOrNull { it.name.equals(full, true) }
    val resolver = LocalContext.current.contentResolver
    val open = remember(old?.uri, work.parts.map { it.uri }) { work.parts.firstOrNull { it !== window.part && old != null && Place.same(resolver, it.uri, old.uri) } } // another tab would lose its file

    fun save() { if (clean.isNotEmpty() && files != null && open == null) { close(); work.saveInto(window, folder, full, old?.uri) } }
    fun makeFolder() {
        val n = Library.clean(naming.orEmpty())
        naming = null
        if (n.isEmpty()) return
        if (place != null) {
            val at = folder
            scope.launch { if (n in inside || work.makeFolder(place, at, n)) { if (folder == at) folder = "$at$n/" } else work.current?.say("The folder could not be made") }
            return
        }
        folder = folder + n + "/"
        if (folder !in made) made += folder
    }

    // The list gives way to the keyboard, so that the buttons can always be reached.
    ScaledDialog(close, DialogProperties(dismissOnClickOutside = false, usePlatformDefaultWidth = false, decorFitsSystemWindows = false)) {
        Box(Modifier.fillMaxSize().safeDrawingPadding().padding(8.dp), Alignment.Center) { Column(Modifier.widthIn(max = 560.dp).background(c.panel, shape).border(1.dp, c.line, shape)) {
            Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 18.dp, end = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Label(if (window.inserts) "Insert Part" else if (!window.saves) "Open" else window.output?.let { "Export ${it.title}" } ?: "Save", Modifier.weight(1f), 17, bold = true)
                IconButton("close", "Close files", close)
            }
            MenuLine()
            if (window.saves) Row(Modifier.padding(start = 18.dp, end = 18.dp, top = 12.dp), verticalAlignment = Alignment.CenterVertically) {
                Label("Name", Modifier.width(56.dp))
                TextBox(name, { name = it }, "File name", Modifier.weight(1f), "Name of the file", {}, ::save, letters = true)
                Label(window.extension, Modifier.padding(start = 8.dp), color = c.dim)
            }
            Row(Modifier.fillMaxWidth().height(48.dp).padding(start = 12.dp, end = 12.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                val path = listOf(place?.name ?: "TabCAD") + folder.split('/').filter { it.isNotEmpty() }
                Row(Modifier.weight(1f), verticalAlignment = Alignment.CenterVertically) {
                    path.forEachIndexed { i, part ->
                        if (i > 0) Label("/", color = c.dim)
                        Pressable({ folder = path.subList(1, i + 1).joinToString("") { "$it/" } }, Modifier.height(34.dp).widthIn(max = 160.dp), hint = "Folder $part") { Label(part, Modifier.padding(horizontal = 6.dp), 14, if (i == path.size - 1) c.text else c.accent, bold = i == path.size - 1) }
                    }
                }
                if (window.saves && naming == null) DialogButton("New Folder", { naming = "" })
            }
            naming?.let { text ->
                Row(Modifier.padding(start = 18.dp, end = 12.dp, bottom = 6.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
                    TextBox(text, { naming = it }, "Folder name", Modifier.weight(1f), "Name of the folder", {}, ::makeFolder, letters = true)
                    DialogButton("Create", ::makeFolder, primary = true, enabled = text.isNotBlank())
                    DialogButton("Cancel", { naming = null })
                }
            }
            LazyColumn(Modifier.weight(1f, fill = false).fillMaxWidth().height(230.dp).padding(horizontal = 18.dp).background(c.raised, Rounded).border(1.dp, c.line, Rounded)) {
                if (folder.isEmpty()) {
                    if (place != null) item { FileRow("home", "TabCAD", "Back to the usual folder", false) { window.place = null } }
                    else items(places.size) { i -> FileRow("folder", places[i].name, "Other place", false) { window.place = places[i] } }
                }
                items(folders, { "/$it" }) { f -> FileRow("folder", f, "", false) { folder = "$folder$f/" } }
                items(here, { it.uri.toString() }) { f ->
                    FileRow("block", f.name, DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT).format(Date(f.changed)), f === old) {
                        if (window.saves) name = f.name.dropLast(window.extension.length) else { close(); if (window.inserts) work.insert(f.uri, window.step) else work.open(f.uri) }
                    }
                }
                if (folders.isEmpty() && here.isEmpty()) item { Label(if (files == null) "Looking for files…" else if (window.saves) "No files here yet" else "No saved parts here yet. Files from elsewhere are under Other Place.", Modifier.padding(14.dp), color = c.dim, lines = 2) }
            }
            val note = when {
                open != null -> "This file is open in another tab. Choose another name."
                old != null -> "A file with this name exists and will be replaced."
                window.inserts -> "Tap the file whose bodies should come into this part. A copy is kept in here."
                place != null -> "The file goes into the folder ${place.name}${if (folder.isEmpty()) "" else "/" + folder.dropLast(1)}.".takeIf { window.saves } ?: "Tap a file to open it."
                else -> "Files are kept in Documents/TabCAD on this tablet."
            }
            Label(note, Modifier.padding(start = 18.dp, end = 18.dp, top = 8.dp), 12, if (old != null) c.warning else c.dim, lines = 2)
            Row(Modifier.fillMaxWidth().padding(18.dp, 12.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
                DialogButton("Other Place…", { actions.otherPlace(window) })
                if (window.saves) DialogButton("Cloud…", { actions.cloud(window, (clean.ifEmpty { "Part" }) + window.extension) })
                Spacer(Modifier.weight(1f))
                if (!window.saves || LocalConfiguration.current.screenWidthDp >= 480) DialogButton("Cancel", close) // a phone has only the cross
                if (window.saves) DialogButton(if (old != null) "Replace" else "Save", ::save, primary = true, enabled = clean.isNotEmpty() && files != null && open == null)
            }
        } }
    }
}

@Composable
private fun FileRow(glyph: String, name: String, about: String, lit: Boolean, onClick: () -> Unit) {
    val c = LocalPalette.current
    Pressable(onClick, Modifier.fillMaxWidth().height(40.dp), lit = lit, hint = null) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 10.dp), verticalAlignment = Alignment.CenterVertically) {
            Glyph(glyph, c.dim, c.accent, 18.dp)
            Label(name, Modifier.weight(1f).padding(horizontal = 10.dp), 14)
            Label(about, size = 12, color = c.dim)
        }
    }
}
