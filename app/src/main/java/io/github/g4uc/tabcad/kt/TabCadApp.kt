package io.github.g4uc.tabcad.kt

import android.app.Application
import android.util.Log

/** Open parts live as long as the process, so a new window finds them as they were. */
class TabCadApp : Application() {
    val workspace by lazy { Workspace(this) }
}

/** Off unless switched on with `adb shell setprop log.tag.TabCAD DEBUG`. */
val debug: Boolean = Log.isLoggable("TabCAD", Log.DEBUG)
fun trace(text: String) { if (debug) Log.d("TabCAD", text) }
