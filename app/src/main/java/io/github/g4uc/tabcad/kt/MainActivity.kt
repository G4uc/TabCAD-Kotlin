package io.github.g4uc.tabcad.kt

import android.content.Context
import android.net.Uri
import android.os.Bundle
import android.view.KeyEvent
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.WindowInsets
import android.widget.FrameLayout
import androidx.activity.ComponentActivity
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts.CreateDocument
import androidx.activity.result.contract.ActivityResultContracts.OpenDocument
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.ComposeView
import androidx.core.view.WindowCompat
import io.github.g4uc.tabcad.kt.ui.Actions
import io.github.g4uc.tabcad.kt.ui.BOTTOM_HEIGHT
import io.github.g4uc.tabcad.kt.ui.CloseAnswer
import io.github.g4uc.tabcad.kt.ui.DarkPalette
import io.github.g4uc.tabcad.kt.ui.LightPalette
import io.github.g4uc.tabcad.kt.ui.MainScreen
import io.github.g4uc.tabcad.kt.ui.TOP_HEIGHT

class MainActivity : ComponentActivity(), Actions {
    private val work get() = (application as TabCadApp).workspace
    private val settings by lazy { getSharedPreferences("settings", Context.MODE_PRIVATE) }
    private lateinit var view: SceneView

    private var theme by mutableStateOf("") // empty = like the system
    private var dark = false
    override var closing by mutableStateOf<Part?>(null)
    private var saving: Part? = null // the part a file picker was opened for
    private var closeAfterSave = false

    // Every picker has its own answer, so a cancelled one can never do another one's work.
    private val openPicker = registerForActivityResult(OpenDocument()) { uri -> if (uri != null) work.open(uri) }
    private val savePicker = registerForActivityResult(CreateDocument(FILE_TYPE)) { uri -> saved(uri) }
    private val stlPicker = registerForActivityResult(CreateDocument(FILE_TYPE)) { uri ->
        val part = saving ?: work.current
        saving = null
        if (uri != null && part != null) work.exportStl(part, uri)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        window.isNavigationBarContrastEnforced = false
        theme = settings.getString("theme", "") ?: ""
        view = SceneView(this, work.scene)
        val controls = ComposeView(this).apply {
            setContent {
                val system = isSystemInDarkTheme()
                val now = if (theme.isEmpty()) system else theme == "dark"
                LaunchedEffect(now) {
                    dark = now
                    work.scene.setDark(now)
                    WindowCompat.getInsetsController(window, window.decorView).run { isAppearanceLightStatusBars = !now; isAppearanceLightNavigationBars = !now }
                }
                MainScreen(work, this@MainActivity, if (now) DarkPalette else LightPalette)
            }
        }
        val root = RootView(this, work.scene)
        root.addView(view, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        root.addView(controls, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        root.setOnApplyWindowInsetsListener { _, insets -> // the 3D view fills the space between the bars
            val i = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
            val dp = resources.displayMetrics.density
            val p = view.layoutParams as FrameLayout.LayoutParams
            val top = i.top + Math.round(TOP_HEIGHT * dp)
            val bottom = i.bottom + Math.round(BOTTOM_HEIGHT * dp)
            if (p.leftMargin != i.left || p.topMargin != top || p.rightMargin != i.right || p.bottomMargin != bottom) {
                p.setMargins(i.left, top, i.right, bottom)
                view.layoutParams = p
            }
            insets
        }
        setContentView(root)
        work.scene.surface = view
    }

    override fun onResume() { super.onResume(); view.onResume() }
    override fun onPause() { view.onPause(); super.onPause() }
    override fun onStop() { work.backupNow(); super.onStop() }
    override fun onDestroy() {
        if (work.scene.surface === view) work.scene.surface = null
        super.onDestroy()
    }

    // ---- files -----------------------------------------------------------------

    override fun open() = openPicker.launch(arrayOf("*/*"))
    override fun save(part: Part) = save(part, false)
    private fun save(part: Part, thenClose: Boolean) {
        if (!part.canEdit) return
        if (part.uri != null) work.save(part) { if (thenClose) work.close(part) }
        else { saving = part; closeAfterSave = thenClose; savePicker.launch(part.name + ".tabcad") }
    }
    override fun saveAs(part: Part) { saving = part; closeAfterSave = false; savePicker.launch(part.name + ".tabcad") }
    override fun exportStl(part: Part) { saving = part; stlPicker.launch(part.name + ".stl") }
    private fun saved(uri: Uri?) {
        val part = saving ?: work.current
        val close = closeAfterSave && saving != null
        saving = null
        closeAfterSave = false
        if (uri != null && part != null) work.saveTo(part, uri) { if (close) work.close(part) }
    }

    override fun close(part: Part) { if (part.dirty) { work.select(part); closing = part } else work.close(part) }
    override fun closeAnswer(answer: CloseAnswer) {
        val part = closing ?: return
        closing = null
        when (answer) {
            CloseAnswer.Save -> save(part, true)
            CloseAnswer.Discard -> work.close(part)
            CloseAnswer.Cancel -> Unit
        }
    }

    override fun toggleTheme() {
        theme = if (dark) "light" else "dark"
        settings.edit().putString("theme", theme).apply()
    }

    // ---- keyboard ----------------------------------------------------------------

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        val part = work.current ?: return super.onKeyDown(keyCode, event)
        if (event.isCtrlPressed) when (keyCode) {
            KeyEvent.KEYCODE_Z -> if (event.isShiftPressed) work.redo() else work.undo()
            KeyEvent.KEYCODE_Y -> work.redo()
            KeyEvent.KEYCODE_S -> if (event.isShiftPressed) saveAs(part) else save(part)
            KeyEvent.KEYCODE_O -> open()
            KeyEvent.KEYCODE_N -> work.newBlock()
            KeyEvent.KEYCODE_W -> close(part)
            KeyEvent.KEYCODE_TAB -> work.select(work.parts[(work.parts.indexOf(part) + 1) % work.parts.size])
            else -> return super.onKeyDown(keyCode, event)
        } else if (keyCode == KeyEvent.KEYCODE_F && part.canEdit) work.filletOpen = true
        else return super.onKeyDown(keyCode, event)
        return true
    }

    private companion object { const val FILE_TYPE = "application/octet-stream" }
}
