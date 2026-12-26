package io.github.g4uc.tabcad.kt

import android.content.Context
import android.content.SharedPreferences
import android.os.Build
import android.view.InputDevice
import android.view.MotionEvent
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlin.properties.ReadWriteProperty
import kotlin.reflect.KProperty

/** What the user chose; every change is stored at once. */
class Settings(context: Context) {
    private val store = context.getSharedPreferences("settings", Context.MODE_PRIVATE)

    private fun <T> saved(first: T, write: SharedPreferences.Editor.(T) -> Unit) = object : ReadWriteProperty<Any?, T> {
        private var state by mutableStateOf(first)
        override fun getValue(thisRef: Any?, property: KProperty<*>) = state
        override fun setValue(thisRef: Any?, property: KProperty<*>, value: T) { state = value; store.edit().apply { write(value) }.apply() }
    }

    /** "light", "dark" or empty: like the system. */
    var theme by saved(store.getString("theme", "") ?: "") { putString("theme", it) }
    var contrast by saved(store.getBoolean("contrast", false)) { putBoolean("contrast", it) }
    var endlessGrid by saved(store.getBoolean("endlessGrid", true)) { putBoolean("endlessGrid", it) }
    /** Minutes from the first unsaved change until the part is saved to its file, 0 = never. */
    var autosave by saved(store.getInt("autosave", 0)) { putInt("autosave", it) }
    /** Off: there is no pen, so its button must not be needed for anything. */
    var penMode by saved(store.getBoolean("penMode", hasPen())) { putBoolean("penMode", it) }
    /** The pen that was used last, null = none yet */
    var pen by saved(Pen.read(store.getString("pen", null))) { putString("pen", it?.text) }; private set
    private var penDevice = -1
    private var penMaker = ""
    /** Every event of a pen comes here, so that the app knows what this one can do. */
    fun penUsed(e: MotionEvent, index: Int) {
        if (e.deviceId != penDevice) { penDevice = e.deviceId; penMaker = Pen.makerOf(e.device) }
        val known = pen?.takeIf { it.maker == penMaker }
        val now = (known ?: Pen(penMaker)).after(e, index)
        if (now === known) return
        pen = now
        trace("pen is ${now.about}")
        if (!penMode && !store.contains("penMode")) penMode = true // nobody has chosen yet, and there is a pen
    }
    fun penHasButton() { pen?.takeIf { !it.button }?.let { pen = it.copy(button = true) } }
    /** Without a button on the pen the menu needs one on the screen. */
    val menuButton get() = !penMode || pen?.hasButton != true && !Build.MANUFACTURER.equals("samsung", true)
    /** Which hand has the pen: a finger of the other one is held on the screen to select several. */
    var leftHanded by saved(store.getBoolean("leftHanded", false)) { putBoolean("leftHanded", it) }
    /** How far the window of a command was moved from its place at the right, in dp */
    var windowX by saved(store.getFloat("windowX", 0f)) { putFloat("windowX", it) }
    var windowY by saved(store.getFloat("windowY", 0f)) { putFloat("windowY", it) }
    /** Commands of the marking menu, clockwise from the top. */
    var menu by saved(readMenu(store.getString("menu", null), DEFAULT_MENU)) { list -> putString("menu", list.joinToString(",") { it.name }) }

    /** The same for an open sketch */
    var sketchMenu by saved(readMenu(store.getString("sketchMenu", null), DEFAULT_SKETCH_MENU)) { list -> putString("sketchMenu", list.joinToString(",") { it.name }) }

    /** Lines of a title block that the next drawing begins with: who draws for whom, and which fields it shows */
    var titleBlock by saved(store.getString("titleBlock", null).orEmpty()) { putString("titleBlock", it) }

    /** Colours of the Render mode that the user mixed, the newest first */
    var colors by saved(store.getString("colors", null).orEmpty().split(',').mapNotNull { it.toIntOrNull(16) }.take(OWN_COLORS)) { list -> putString("colors", list.joinToString(",") { "%06x".format(it) }) }

    /** What stands in the toolbar, for every section of it */
    var tools by saved(ToolGroup.entries.associateWith { Tools.read(store.getString("tools${it.name}", null), it) }) { all -> for ((section, t) in all) if (t == section.first) remove("tools${section.name}") else putString("tools${section.name}", t.text()) }

    private fun readMenu(text: String?, first: List<Command>): List<Command> {
        val names = text?.split(',') ?: return first
        return List(DEFAULT_MENU.size) { i -> Command.entries.firstOrNull { it.name == names.getOrNull(i) } ?: Command.None }
    }
    private fun hasPen() = InputDevice.getDeviceIds().any { InputDevice.getDevice(it)?.supportsSource(InputDevice.SOURCE_STYLUS) == true }

    companion object {
        const val OWN_COLORS = 6
        val DEFAULT_MENU = listOf(Command.Sketch, Command.Extrude, Command.Fit, Command.Fillet, Command.Undo, Command.Redo, Command.Clear, Command.Shell)
        val DEFAULT_SKETCH_MENU = listOf(Command.Line, Command.Rectangle, Command.Dimension, Command.Circle, Command.Undo, Command.Trim, Command.Select, Command.Finish)
        val AUTOSAVE_MINUTES = listOf(0, 1, 2, 5, 10, 30)
    }
}
