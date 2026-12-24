package io.github.g4uc.tabcad.kt

import android.content.Context
import android.content.SharedPreferences
import android.view.InputDevice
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
    /** Commands of the marking menu, clockwise from the top. */
    var menu by saved(readMenu(store.getString("menu", null))) { list -> putString("menu", list.joinToString(",") { it.name }) }

    private fun readMenu(text: String?): List<Command> {
        val names = text?.split(',') ?: return DEFAULT_MENU
        return List(DEFAULT_MENU.size) { i -> Command.entries.firstOrNull { it.name == names.getOrNull(i) } ?: Command.None }
    }
    private fun hasPen() = InputDevice.getDeviceIds().any { InputDevice.getDevice(it)?.supportsSource(InputDevice.SOURCE_STYLUS) == true }

    companion object {
        val DEFAULT_MENU = listOf(Command.Fillet, Command.None, Command.Fit, Command.None, Command.Undo, Command.None, Command.Clear, Command.None)
        val AUTOSAVE_MINUTES = listOf(0, 1, 2, 5, 10, 30)
    }
}
