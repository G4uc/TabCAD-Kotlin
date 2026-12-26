package io.github.g4uc.tabcad.kt

import android.content.ClipData
import android.content.ComponentName
import android.content.Intent
import android.content.pm.PackageManager
import android.content.res.Configuration
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.KeyEvent
import android.view.WindowManager
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.widget.FrameLayout
import androidx.activity.ComponentActivity
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts.CreateDocument
import androidx.activity.result.contract.ActivityResultContracts.OpenDocument
import androidx.activity.result.contract.ActivityResultContracts.OpenDocumentTree
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.ComposeView
import androidx.core.content.FileProvider
import androidx.core.content.IntentCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import io.github.g4uc.tabcad.kt.ui.Actions
import io.github.g4uc.tabcad.kt.ui.BOTTOM_HEIGHT
import io.github.g4uc.tabcad.kt.ui.CloseAnswer
import io.github.g4uc.tabcad.kt.ui.MainScreen
import io.github.g4uc.tabcad.kt.ui.TOP_HEIGHT
import io.github.g4uc.tabcad.kt.ui.paletteFor
import java.io.File

class AppActivity : ComponentActivity(), Actions {
    private val work get() = (application as TabCadApp).workspace
    override val settings get() = (application as TabCadApp).settings
    private lateinit var view: SceneView

    private var dark = false
    override var closing by mutableStateOf<Part?>(null)
    private var saving: Part? = null // the part a file picker was opened for
    private var closeAfterSave = false

    // Every picker has its own answer, so a cancelled one can never do another one's work.
    private val openPicker = registerForActivityResult(OpenDocument()) { uri ->
        val window = inserting
        inserting = null
        if (uri != null) if (window != null) work.insertPicked(uri, window.step) else work.open(uri)
    }
    private val fontPicker = registerForActivityResult(OpenDocument()) { uri -> if (uri != null) work.addFont(uri) }
    private val svgPicker = registerForActivityResult(OpenDocument()) { uri -> if (uri != null) work.openSvg(uri) }
    private val picturePicker = registerForActivityResult(OpenDocument()) { uri -> if (uri != null) work.loadPicture(uri) }
    private var inserting: FileWindow? = null // what the picker was opened for
    private val folderPicker = registerForActivityResult(OpenDocumentTree()) { uri -> if (uri != null) work.usePlace(uri) }
    private val savePicker = registerForActivityResult(CreateDocument(FILE_TYPE)) { uri -> saved(uri) }
    private var output = Output.ThreeMf
    private var quality = 1
    private val exportPicker = registerForActivityResult(CreateDocument(FILE_TYPE)) { uri ->
        val part = saving ?: work.current
        saving = null
        if (uri != null && part != null) work.export(part, uri, output, quality)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        savedInstanceState?.let { output = Output.entries[it.getInt("output")]; quality = it.getInt("quality"); if (it.getBoolean("inserts")) inserting = FileWindow(null, inserts = true, step = it.getInt("step")) }
        window.isNavigationBarContrastEnforced = false
        view = SceneView(this, work.scene, settings)
        val controls = ComposeView(this).apply {
            setContent {
                val system = isSystemInDarkTheme()
                val look = settings.look
                val now = if (look.theme.isEmpty()) system else look.theme == "dark"
                SideEffect { dark = now }
                LaunchedEffect(settings.penMode) { work.scene.setPenMode(settings.penMode) }
                LaunchedEffect(settings.leftHanded) { work.scene.setLeftHanded(settings.leftHanded) }
                LaunchedEffect(look.icon) { showIcon(look.icon) }
                LaunchedEffect(look.scale) { view.requestApplyInsets() } // the bars have another height
                LaunchedEffect(now, look) {
                    work.scene.setStyle(now, look)
                    WindowCompat.getInsetsController(window, window.decorView).run { isAppearanceLightStatusBars = !now; isAppearanceLightNavigationBars = !now }
                }
                MainScreen(work, this@AppActivity, paletteFor(now, look))
            }
        }
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE) // else nobody tells how high the keyboard is
        val root = RootView(this, work.scene, settings)
        root.addView(view, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        root.addView(controls, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        root.setOnApplyWindowInsetsListener { _, insets -> // the 3D view fills the space between the bars
            val i = WindowInsetsCompat.toWindowInsetsCompat(insets).getInsets(WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout())
            val dp = resources.scaledDensity()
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
        if (savedInstanceState == null) receive(intent)
    }
    /**
     * Turns on the entry of the home screen with this icon, and the others off. Android closes a window that was opened from an entry
     * when that is turned off, so the app first opens itself again from the new one. What is being worked on stays in the memory.
     */
    private fun showIcon(icon: Accent) {
        fun name(a: Accent) = ComponentName(packageName, "io.github.g4uc.tabcad.kt." + if (a == Accent.Blue) "MainActivity" else "Icon${a.name}")
        fun set(a: Accent, on: Boolean) {
            val state = if (on) PackageManager.COMPONENT_ENABLED_STATE_ENABLED else PackageManager.COMPONENT_ENABLED_STATE_DISABLED
            val now = packageManager.getComponentEnabledSetting(name(a)).let { if (it != PackageManager.COMPONENT_ENABLED_STATE_DEFAULT) it else if (a == Accent.Blue) PackageManager.COMPONENT_ENABLED_STATE_ENABLED else PackageManager.COMPONENT_ENABLED_STATE_DISABLED }
            if (now != state) { packageManager.setComponentEnabledSetting(name(a), state, PackageManager.DONT_KILL_APP); trace("icon ${a.name} $on") }
        }
        set(icon, true) // first, so that there is always one
        val from = intent.component
        if (from != name(icon) && Accent.entries.any { from == name(it) }) {
            finishAndRemoveTask() // else the new window joins the old task, which still belongs to the old entry
            applicationContext.startActivity(Intent.makeMainActivity(name(icon)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
            return // the new window turns the others off
        }
        for (a in Accent.entries) if (a != icon) set(a, false)
    }

    override fun onNewIntent(intent: Intent) { super.onNewIntent(intent); receive(intent) }
    /** A file that was opened in, or shared from, another app */
    private fun receive(intent: Intent) {
        if (intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY != 0) return
        val uri = when (intent.action) {
            Intent.ACTION_VIEW -> intent.data
            Intent.ACTION_SEND -> IntentCompat.getParcelableExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)
            else -> null
        }
        if (uri?.scheme == "content" && uri.authority != "$packageName.files") work.open(uri, lent = true)
    }

    override fun onConfigurationChanged(now: Configuration) { super.onConfigurationChanged(now); view.requestApplyInsets() }
    override fun onResume() { super.onResume(); view.onResume() }
    override fun onPause() { view.onPause(); super.onPause() }
    override fun onStop() { work.backupNow(); super.onStop() }
    override fun onDestroy() {
        if (work.scene.surface === view) work.scene.surface = null
        super.onDestroy()
    }

    override fun onSaveInstanceState(state: Bundle) { // the system may end the app while a file is picked
        super.onSaveInstanceState(state)
        state.putInt("output", output.ordinal)
        state.putInt("quality", quality)
        inserting?.let { state.putBoolean("inserts", true); state.putInt("step", it.step) }
    }

    // ---- files -----------------------------------------------------------------

    override fun open() { work.files = FileWindow(null) }
    /** To save, only the folder is chosen in Android's window and ours goes on with it; a file to open is picked there. */
    override fun otherPlace(window: FileWindow) {
        if (window.saves) { folderPicker.launch(window.place?.start ?: Place.DOCUMENTS); return }
        work.files = null
        inserting = window.takeIf { it.inserts }
        openPicker.launch(arrayOf("*/*"))
    }
    /** Saves with Android's own window: apps for the cloud give no folders to others. */
    override fun cloud(window: FileWindow, name: String) {
        work.files = null
        saving = window.part
        val kind = window.output
        if (kind == null) { closeAfterSave = window.thenClose; savePicker.launch(name) }
        else { output = kind; quality = window.quality; exportPicker.launch(name) }
    }
    override fun pickSvg() = svgPicker.launch(arrayOf("*/*")) // some apps do not know the type of an SVG
    override fun pickPicture() = picturePicker.launch(arrayOf("image/*"))
    override fun addFont() = fontPicker.launch(arrayOf("*/*")) // many apps do not know the type of a font
    override fun save(part: Part) = save(part, false)
    private fun save(part: Part, thenClose: Boolean) {
        if (!part.canEdit) return
        if (part.uri != null) work.save(part) { if (thenClose) work.close(part) }
        else work.files = FileWindow(part, thenClose = thenClose)
    }
    override fun saveAs(part: Part) { work.files = FileWindow(part) }
    override fun export(part: Part, output: Output, quality: Int, name: String) { work.files = FileWindow(part, output, quality, name = name) }
    override fun share(part: Part, output: Output, quality: Int, name: String) {
        work.share(part, output, quality, name) { send(it, output.type) }
    }
    override fun sharePicture(file: File) = send(file, "image/png")
    private fun send(file: File, type: String) {
        val uri = FileProvider.getUriForFile(this, "$packageName.files", file)
        val send = Intent(Intent.ACTION_SEND).setType(type).putExtra(Intent.EXTRA_STREAM, uri).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        send.clipData = ClipData.newRawUri(file.name, uri)
        startActivity(Intent.createChooser(send, null))
    }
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
        settings.look = settings.look.copy(theme = if (dark) "light" else "dark")
    }

    // ---- keyboard ----------------------------------------------------------------

    override fun dispatchKeyEvent(event: KeyEvent) = view.penKey(event) || super.dispatchKeyEvent(event)

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        val part = work.current ?: return super.onKeyDown(keyCode, event)
        if (event.isCtrlPressed) when (keyCode) {
            KeyEvent.KEYCODE_Z -> if (event.isShiftPressed) work.redo() else work.undo()
            KeyEvent.KEYCODE_Y -> work.redo()
            KeyEvent.KEYCODE_S -> if (event.isShiftPressed) saveAs(part) else save(part)
            KeyEvent.KEYCODE_O -> open()
            KeyEvent.KEYCODE_N -> work.newFile()
            KeyEvent.KEYCODE_W -> close(part)
            KeyEvent.KEYCODE_TAB -> work.select(work.parts[(work.parts.indexOf(part) + 1) % work.parts.size])
            else -> return super.onKeyDown(keyCode, event)
        } else if (work.sheet != null) when (keyCode) {
            KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_FORWARD_DEL -> work.draw("delete")
            KeyEvent.KEYCODE_D -> work.sheet?.dimensioning = true
            else -> return super.onKeyDown(keyCode, event)
        } else {
            val command = (if (work.scene.sketch != null) SKETCH_KEYS else KEYS)[keyCode] ?: return super.onKeyDown(keyCode, event)
            command.run(work, this)
        }
        return true
    }

    private companion object {
        const val FILE_TYPE = "application/octet-stream"
        // The same letters as in Fusion
        val KEYS = mapOf(KeyEvent.KEYCODE_E to Command.Extrude, KeyEvent.KEYCODE_F to Command.Fillet, KeyEvent.KEYCODE_S to Command.Sketch)
        val SKETCH_KEYS = mapOf(
            KeyEvent.KEYCODE_L to Command.Line, KeyEvent.KEYCODE_R to Command.Rectangle, KeyEvent.KEYCODE_C to Command.Circle, KeyEvent.KEYCODE_D to Command.Dimension,
            KeyEvent.KEYCODE_T to Command.Trim, KeyEvent.KEYCODE_P to Command.Project, KeyEvent.KEYCODE_X to Command.Construction, KeyEvent.KEYCODE_O to Command.Offset,
            KeyEvent.KEYCODE_DEL to Command.Delete, KeyEvent.KEYCODE_FORWARD_DEL to Command.Delete)
    }
}
