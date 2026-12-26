package io.github.g4uc.tabcad.kt

import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL

/** Is there a newer version on GitHub? The app goes to the internet only here, and only when it is asked to. */
object Updates {
    const val PAGE = "https://github.com/G4uc/TabCAD/releases/latest"

    /** The newest version, such as 4.5: the page of the newest release leads to one with its name. Not for the UI thread. */
    fun newest(): String {
        val c = URL(PAGE).openConnection() as HttpURLConnection
        try {
            c.requestMethod = "HEAD"
            c.instanceFollowRedirects = false
            c.connectTimeout = 10_000
            c.readTimeout = 10_000
            c.setRequestProperty("User-Agent", "TabCAD") // Android would tell the model of the tablet
            c.responseCode
            return c.getHeaderField("Location")?.substringAfter("/releases/tag/v", "")?.takeIf { numbers(it).isNotEmpty() } ?: throw IOException("no release in the answer")
        } finally { c.disconnect() }
    }
    private fun numbers(version: String): List<Int> = version.split('.').map { it.toIntOrNull() ?: return emptyList() }
    /** 4.5 and 4.5.0 are the same. */
    fun isNewer(version: String, than: String): Boolean {
        val a = numbers(version)
        val b = numbers(than)
        for (i in 0 until maxOf(a.size, b.size)) { val d = (a.getOrNull(i) ?: 0) - (b.getOrNull(i) ?: 0); if (d != 0) return d > 0 }
        return false
    }
}
