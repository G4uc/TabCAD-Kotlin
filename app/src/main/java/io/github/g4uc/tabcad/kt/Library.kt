package io.github.g4uc.tabcad.kt

import android.content.ContentResolver
import android.content.ContentUris
import android.content.ContentValues
import android.net.Uri
import android.provider.MediaStore
import android.provider.MediaStore.Files.FileColumns
import java.io.OutputStream

/** A file that the app has made. [folder] is below Documents/TabCAD: empty, or "Name/", or "Name/Other/". */
class SavedFile(val uri: Uri, val name: String, val folder: String, val changed: Long)

/**
 * The files in Documents/TabCAD. Android lets an app make files there and see its own ones without any permission,
 * and they stay when the app is removed. Not for the UI thread.
 */
class Library(private val resolver: ContentResolver) {
    private val all: Uri = MediaStore.Files.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY)

    fun files(): List<SavedFile> {
        val columns = arrayOf(FileColumns._ID, FileColumns.DISPLAY_NAME, FileColumns.RELATIVE_PATH, FileColumns.DATE_MODIFIED)
        val found = ArrayList<SavedFile>()
        resolver.query(all, columns, "${FileColumns.RELATIVE_PATH} LIKE ?", arrayOf("$ROOT%"), "${FileColumns.DATE_MODIFIED} DESC")?.use {
            while (it.moveToNext()) {
                val name = it.getString(1) ?: continue
                val path = it.getString(2) ?: continue
                if (path.startsWith(ROOT) && name.substringAfterLast('.', "").lowercase() in KNOWN) found += SavedFile(ContentUris.withAppendedId(all, it.getLong(0)), name, path.removePrefix(ROOT), it.getLong(3) * 1000)
            }
        }
        return found
    }
    /** An empty file, or null when Android refuses it. */
    fun create(folder: String, name: String): Uri? = resolver.insert(all, ContentValues().apply {
        put(FileColumns.DISPLAY_NAME, name)
        put(FileColumns.MIME_TYPE, "application/octet-stream") // so Android leaves the ending of the name alone
        put(FileColumns.RELATIVE_PATH, ROOT + folder)
    })
    /** Saves a picture where the gallery shows it. */
    fun picture(name: String, write: (OutputStream) -> Boolean): Boolean {
        val uri = resolver.insert(MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY), ContentValues().apply {
            put(MediaStore.Images.Media.DISPLAY_NAME, "$name.png")
            put(MediaStore.Images.Media.MIME_TYPE, "image/png")
            put(MediaStore.Images.Media.RELATIVE_PATH, PICTURES)
            put(MediaStore.Images.Media.IS_PENDING, 1)
        }) ?: return false
        val done = runCatching { resolver.openOutputStream(uri)?.use(write) == true }.getOrElse { trace("picture not written: $it"); false }
        if (done) resolver.update(uri, ContentValues().apply { put(MediaStore.Images.Media.IS_PENDING, 0) }, null, null) else drop(uri)
        return done
    }
    /** Takes away what [create] made when nothing could be written into it. */
    fun drop(uri: Uri) { runCatching { resolver.delete(uri, null, null) } }

    companion object {
        const val ROOT = "Documents/TabCAD/"
        const val PICTURES = "Pictures/TabCAD"
        private val KNOWN = setOf("tabcad", "stl", "obj", "3mf", "pdf", "dxf")

        /** A name that every file system takes. */
        fun clean(name: String) = name.map { if (it.code < 32 || it in "\\/:*?\"<>|") '_' else it }.joinToString("").trim(' ', '.').take(100).trim(' ', '.')
    }
}
