package io.github.g4uc.tabcad.kt

import android.content.ContentResolver
import android.content.ContentUris
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.provider.MediaStore
import android.provider.MediaStore.Files.FileColumns
import java.util.concurrent.ConcurrentHashMap

/**
 * A folder outside of Documents/TabCAD that the user has given to the app, with everything in it. Folders below it are
 * named like in [SavedFile]: empty, or "Name/", or "Name/Other/". Not for the UI thread, except [name].
 */
class Place(private val resolver: ContentResolver, private val tree: Uri) {
    class Content(val folders: List<String>, val files: List<SavedFile>)

    private val ids = ConcurrentHashMap(mapOf("" to DocumentsContract.getTreeDocumentId(tree)))
    val name: String = runCatching {
        resolver.query(uri(ids.getValue("")), arrayOf(Document.COLUMN_DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }
    }.getOrNull() ?: tree.lastPathSegment?.trimEnd('/')?.substringAfterLast('/')?.substringAfterLast(':').orEmpty().ifEmpty { "Other place" }

    private fun uri(id: String): Uri = DocumentsContract.buildDocumentUriUsingTree(tree, id)

    /** Where Android's window begins when another folder is chosen */
    val start: Uri get() = uri(ids.getValue(""))

    /** What is in the [folder]; null when it is not there any more. */
    fun look(folder: String): Content? = runCatching {
        val id = ids[folder] ?: return null
        val columns = arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_LAST_MODIFIED)
        val folders = ArrayList<String>()
        val files = ArrayList<SavedFile>()
        val rows = resolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, id), columns, null, null, null) ?: return null
        rows.use {
            while (it.moveToNext()) {
                val name = it.getString(1) ?: continue
                if (it.getString(2) == Document.MIME_TYPE_DIR) { folders += name; ids["$folder$name/"] = it.getString(0) }
                else files += SavedFile(uri(it.getString(0)), name, folder, if (it.isNull(3)) 0 else it.getLong(3))
            }
        }
        Content(folders.filter { !it.startsWith(".") }, files.sortedByDescending { it.changed })
    }.getOrElse { trace("place not read: $it"); null }

    /** An empty file, or null when it cannot be made. */
    fun create(folder: String, name: String): Uri? = make(folder, name, "application/octet-stream")
    fun makeFolder(folder: String, name: String): Boolean {
        ids["$folder$name/"] = DocumentsContract.getDocumentId(make(folder, name, Document.MIME_TYPE_DIR) ?: return false)
        return true
    }
    private fun make(folder: String, name: String, type: String) = runCatching { DocumentsContract.createDocument(resolver, uri(ids.getValue(folder)), type, name) }.getOrElse { trace("not made: $it"); null }

    companion object {
        val DOCUMENTS: Uri = DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:Documents")
        /** Those that the user has given and that can still be written, the newest first */
        fun all(resolver: ContentResolver): List<Place> = resolver.persistedUriPermissions.filter { it.isWritePermission && DocumentsContract.isTreeUri(it.uri) }.sortedByDescending { it.persistedTime }.take(6).map { Place(resolver, it.uri) }
        fun drop(resolver: ContentResolver, file: Uri) { runCatching { DocumentsContract.deleteDocument(resolver, file) } }
        /** The same file can come from Android's picker, from a folder and from [Library]. */
        fun same(resolver: ContentResolver, a: Uri?, b: Uri?): Boolean {
            if (a == b) return true
            if (a == null || b == null) return false
            if (a.authority == b.authority && runCatching { DocumentsContract.getDocumentId(a) == DocumentsContract.getDocumentId(b) }.getOrDefault(false)) return true
            val path = pathOf(resolver, a) ?: return false
            return path == pathOf(resolver, b)
        }
        /** Where a file is in the shared storage, like "Documents/TabCAD/a.tabcad"; null when nobody tells. */
        private fun pathOf(resolver: ContentResolver, uri: Uri): String? = runCatching {
            val media = when (uri.authority) {
                "com.android.externalstorage.documents" -> {
                    val id = DocumentsContract.getDocumentId(uri)
                    return@runCatching if (id.startsWith("primary:")) id.removePrefix("primary:") else if (id.startsWith("home:")) "Documents/" + id.removePrefix("home:") else null
                }
                "com.android.providers.media.documents" -> ContentUris.withAppendedId(MediaStore.Files.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY), DocumentsContract.getDocumentId(uri).substringAfter(':').toLong())
                MediaStore.AUTHORITY -> uri
                else -> return@runCatching null
            }
            resolver.query(media, arrayOf(FileColumns.RELATIVE_PATH, FileColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst() && !it.isNull(0) && !it.isNull(1)) it.getString(0) + it.getString(1) else null }
        }.getOrNull()
    }
}
