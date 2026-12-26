package io.github.g4uc.tabcad.kt.ui

import android.os.SystemClock
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.g4uc.tabcad.kt.Choice
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.Form
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Kind
import io.github.g4uc.tabcad.kt.Limit
import io.github.g4uc.tabcad.kt.Role
import io.github.g4uc.tabcad.kt.Scene3D
import io.github.g4uc.tabcad.kt.Size
import io.github.g4uc.tabcad.kt.Workspace

private val LABEL = 76.dp

/** Command window like Fusion's: selections, values, OK and Cancel. The fields come from [Kind]. */
@Composable
fun CommandWindow(work: Workspace, modifier: Modifier) {
    val form = work.form ?: return
    key(form) {
        val c = LocalPalette.current
        val focus = LocalFocusManager.current
        val preview = work.preview
        val spec = form.spec()
        val cancel: () -> Unit = { focus.clearFocus(); work.closeForm() }
        val ok: () -> Unit = { focus.clearFocus(); work.confirm() }
        LaunchedEffect(spec) { work.showPreview() }
        val scroll = rememberScrollState()
        // What is wrong, and the button that helps, stand below the values and must be seen
        LaunchedEffect(preview.failed) { if (preview.failed) snapshotFlow { scroll.maxValue }.collect { if (it != Int.MAX_VALUE) scroll.animateScrollTo(it) } }
        BackHandler(onBack = cancel)
        Panel(modifier.width(286.dp)) {
            Heading((if (form.step >= 0) "EDIT " else "") + if (form.kind == Kind.Sketch && form.step < 0) "CREATE SKETCH" else form.kind.title.uppercase())
            Column(Modifier.weight(1f, false).verticalScroll(scroll)) {
                for (role in form.kind.roles) PickRow(work, form, role)
                for (field in form.kind.fields) {
                    if (!field.shown(form.values)) continue
                    val text = form.values[field.key] ?: field.first
                    if (field is Size) ValueRow(field, text, work.current?.parameters.orEmpty().map { it.name }, form.results[field.key], preview.failed && field.key == form.kind.limit && (form.kind != Kind.Extrude || preview.largest != null), ok) { form.values[field.key] = it }
                    else if (field is Choice) ChoiceRow(field, text, field.named(form.values)) { form.values[field.key] = it }
                }
                val note = Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp)
                val largest = preview.largest
                when {
                    preview.failed -> Label(preview.error.orEmpty(), note, 12, c.warning, lines = 4)
                    form.kind == Kind.Sketch && form.step < 0 -> Label("Set the offset first when the sketch should lie above the plane.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Move -> Label("Pull an arrow or enter the distances. A face stands for its whole body.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Svg -> Label("Pull the arrows or enter the numbers. The browser keeps it as an SVG, so all this can be changed later.", note, 11, c.dim, lines = 4)
                    form.kind == Kind.Insert -> Label("Pull an arrow, or press OK and use Joint or Align to put it in its place.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Align -> Label("Flat faces go against each other, round faces and edges into one line. A component moves as a whole.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Rectangular && form.picks["axis2"].isNullOrEmpty() -> Label("Direction 2 is square to the first one unless you select another.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.Split -> Label("A line of a sketch cuts straight through, upright on its sketch.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.Thread && form.values["groove"] == "own" -> Label("The width of the groove in the bolt, at the top; it gets as deep as fits it. The same numbers in a hole make the nut for it.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Thread -> Label("Standard fits ordinary bolts and nuts. For printing use a clearance of 0.1 to 0.2 mm.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Canvas -> Label("Choose a plane, then pull the arrows or enter the numbers. The picture is only for looking and drawing after it.", note, 11, c.dim, lines = 4)
                    form.kind == Kind.OffsetPlane -> Label("Pull the arrow or enter the distance.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.AnglePlane -> Label("The angle is measured from level, or from the plane that you select.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.Midplane -> Label("Halfway between two parallel planes, or between two sides of a corner.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.TangentPlane -> Label("The angle turns the plane around the cylinder.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.Axis -> Label("A round face or a circle gives the axis through its center.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.CrossAxis -> Label("The line where both planes meet.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.NormalAxis -> Label("It stands on the middle of the face.", note, 11, c.dim, lines = 2)
                    form.kind == Kind.Joint -> Label("Both places meet, and the part can move there as the type allows. What is joined to it goes along.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.AsBuilt -> Label("The parts stay where they are. The first place is the center of the motion.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.RigidGroup -> Label("These parts keep their places to each other. When the first one moves, the others follow.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Ground -> Label("A grounded part stays where it is: no joint, Align or Move takes it away.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.Contact -> Label("When a joint is driven, these parts stop where they touch.", note, 11, c.dim, lines = 3)
                    form.kind == Kind.JointOrigin -> Label("A place for joints that is not in the middle of a face. It goes with its part.", note, 11, c.dim, lines = 3)
                    form.active?.adds == true -> Label("Tap the sections one after the other.", note, 11, c.dim, lines = 2)
                    form.kind.roles.isNotEmpty() -> Label("Hold a finger on the screen to select more.", note, 11, c.dim, lines = 2)
                }
                if (preview.failed && preview.searching) Label("Looking for the largest value…", note, 11, c.dim)
                if (preview.failed && largest != null) DialogButton("Use the largest: ${Limit.shown(largest)} ${if (form.kind == Kind.Extrude) "°" else "mm"}", { form.kind.limit?.let { form.values[it] = Limit.text(largest) } }, note.fillMaxWidth())
            }
            Row(Modifier.align(Alignment.End).padding(12.dp), Arrangement.spacedBy(8.dp)) {
                DialogButton(if (work.current?.busy == true) "Working…" else "OK", ok, primary = true, enabled = form.ready && !preview.failed && work.current?.canEdit == true)
                DialogButton("Cancel", cancel)
            }
        }
    }
}

@Composable
fun Heading(title: String) {
    val c = LocalPalette.current
    val place = LocalWindowPlace.current
    Box(Modifier.fillMaxWidth().height(32.dp).background(c.bar, Rounded).movesWindow(place), Alignment.CenterStart) {
        Label(title, Modifier.padding(start = 12.dp), 12, bold = true)
        if (place?.moved == true) IconButton("dock", "Put the window back", { place.settle(Offset.Zero) }, Modifier.align(Alignment.CenterEnd), size = 32.dp)
        else if (place != null) Glyph("grip", c.dim, c.dim, 18.dp, Modifier.align(Alignment.CenterEnd).padding(end = 0.dp).then(Modifier.at((-7).dp, 0.dp)))
    }
}

/** What is picked for one field. A tap on it makes the next picks go there. */
@Composable
private fun PickRow(work: Workspace, form: Form, role: Role) {
    val c = LocalPalette.current
    val picks = form.picks[role.key].orEmpty()
    val active = form.active === role
    val name = role.fixed.firstOrNull { it.first == picks.firstOrNull() }?.second
    val text = when {
        picks.isEmpty() -> if (active) role.prompt else "Select"
        name != null -> if (role.fixed.first().first.startsWith("a")) "$name axis" else "$name plane"
        else -> Form.ids(picks).let { if (it.size == picks.size) Scene3D.describe(it) else "${picks.size} selected, ${picks.size - it.size} missing" }
    }
    Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Label(role.label, Modifier.width(LABEL))
        Pressable({ work.use(role) }, Modifier.weight(1f).height(34.dp), idle = if (picks.isEmpty()) c.raised else c.hover, border = if (active) c.accent else c.line, hint = "${role.label}: $text") { Label(text, Modifier.padding(horizontal = 6.dp), 12) }
    }
    if (role.fixed.isNotEmpty()) Row(Modifier.padding(start = 12.dp + LABEL, end = 12.dp, top = 6.dp), Arrangement.spacedBy(6.dp)) {
        for ((id, title) in role.fixed) Pressable({ work.pickFixed(role, id) }, Modifier.weight(1f).height(34.dp), idle = c.raised, lit = picks.firstOrNull() == id, border = c.line, hint = if (role.fixed.first().first.startsWith("a")) (if (role.optional) "${role.label}: $title axis" else "$title axis") else "$title plane") { Label(title, bold = true) }
    }
}

@Composable
internal fun ChoiceRow(field: Choice, now: String, options: List<Pair<String, String>> = field.options, onChange: (String) -> Unit) {
    val c = LocalPalette.current
    var open by remember { mutableStateOf(false) }
    Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Label(field.label, Modifier.width(LABEL))
        Box(Modifier.weight(1f)) {
            val title = options.firstOrNull { it.first == now }?.second ?: if (field.key == "pitch") "$now mm" else now
            Pressable({ open = true }, Modifier.fillMaxWidth().height(34.dp), idle = c.raised, border = c.line, hint = "${field.label}: $title") {
                Label(title, Modifier.align(Alignment.CenterStart).padding(start = 10.dp, end = 30.dp))
                Glyph("down", c.dim, c.dim, 18.dp, Modifier.align(Alignment.CenterEnd).padding(end = 0.dp).then(Modifier.at((-6).dp, 0.dp)))
            }
            MenuPopup(open, { open = false }) { for ((value, name) in options) MenuItem(name) { open = false; onChange(value) } }
        }
    }
}

/** Number or expression, with a small keypad. The keyboard opens only when it is asked for. [onKeypad] is the last key of the keypad. */
@Composable
fun ValueField(text: String, onText: (String) -> Unit, name: String, modifier: Modifier, unit: String = "", wrong: Boolean = false, letters: Boolean = false, focused: Boolean = false, parameters: List<String> = emptyList(), onKeypad: (() -> Unit)? = null, onDone: () -> Unit) {
    var typing by remember { mutableStateOf(false) }
    LaunchedEffect(letters) { if (!letters) typing = false }
    if (!letters && !typing) NumberField(text, onText, name, modifier, unit, wrong, focused, parameters, { typing = true }, onDone, onKeypad ?: onDone)
    else TextValueField(text, onText, name, modifier, unit, wrong, focused || letters || typing, { typing = it }, onDone)
}
@Composable
private fun TextValueField(text: String, onText: (String) -> Unit, name: String, modifier: Modifier, unit: String, wrong: Boolean, focused: Boolean, onFocus: (Boolean) -> Unit, onDone: () -> Unit) {
    val c = LocalPalette.current
    var field by remember { mutableStateOf(TextFieldValue(text, TextRange(0, text.length))) }
    if (field.text != text) field = TextFieldValue(text, TextRange(text.length)) // changed from outside
    val request = remember { FocusRequester() }
    var has by remember { mutableStateOf(false) }
    var entered by remember { mutableLongStateOf(0) }
    if (focused) LaunchedEffect(Unit) { request.requestFocus() }
    val plain = Form.number(text) != null
    var goesOn by remember { mutableStateOf(focused && !plain) } // the first letter came from a real keyboard
    BasicTextField(
        field, {
            // The tap that enters the field also places the cursor. The whole value stays selected, so typing replaces it.
            if (it.text != field.text || SystemClock.uptimeMillis() - entered > 400) { field = it; if (it.text != text) onText(it.text) }
        },
        modifier.height(34.dp).background(c.raised, Rounded).border(1.dp, if (wrong) c.warning else if (has) c.accent else c.line, Rounded).focusRequester(request)
            .onFocusChanged { if (it.isFocused && !has) { entered = SystemClock.uptimeMillis(); field = field.copy(selection = TextRange(if (goesOn) field.text.length else 0, field.text.length)); goesOn = false }; if (has != it.isFocused) onFocus(it.isFocused); has = it.isFocused }
            .semantics { contentDescription = name },
        textStyle = TextStyle(color = if (wrong) c.warning else c.text, fontSize = 14.sp, textAlign = TextAlign.Center), singleLine = true, cursorBrush = SolidColor(c.accent),
        keyboardOptions = KeyboardOptions(autoCorrectEnabled = false, keyboardType = KeyboardType.Ascii, imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions { onDone() },
        decorationBox = { inner ->
            Box(Modifier.fillMaxWidth().padding(horizontal = 6.dp), Alignment.Center) {
                inner()
                if (plain && unit.isNotEmpty()) Label(unit, Modifier.align(Alignment.CenterEnd), 11, c.dim)
            }
        })
}

@Composable
fun ValueRow(field: Size, text: String, parameters: List<String>, result: Double?, wrong: Boolean, onDone: () -> Unit, onText: (String) -> Unit) {
    val c = LocalPalette.current
    var letters by remember { mutableStateOf(false) }
    var choosing by remember { mutableStateOf(false) }
    val focus = LocalFocusManager.current
    val number = Form.number(text)
    val low = if (field.flips) -Double.MAX_VALUE else if (field.zero) 0.0 else field.step.coerceAtMost(number ?: field.step)
    fun change(d: Double) { if (number != null) onText(Format.number((number + d).coerceAtLeast(low))) }
    Row(Modifier.padding(start = 12.dp, end = 6.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        if (field.flips) Pressable({ onText(if (text.startsWith("-")) text.drop(1).removeSurrounding("(", ")") else if (number != null) "-$text" else "-($text)") }, Modifier.width(LABEL - 4.dp).height(34.dp), hint = "Flip ${field.label.lowercase()}") {
            Label(field.label, Modifier.align(Alignment.CenterStart).padding(end = if (field.label.length < 10) 20.dp else 0.dp))
            if (field.label.length < 10) Glyph("flip", c.dim, c.accent, 18.dp, Modifier.align(Alignment.CenterEnd))
        } else Label(field.label, Modifier.width(LABEL - 4.dp))
        IconButton("minus", "Smaller ${field.label.lowercase()}", { change(-field.step) }, enabled = number != null, size = 34.dp)
        ValueField(text, onText, "${field.label} value", Modifier.weight(1f), field.unit, wrong || result?.isNaN() == true, letters, parameters = parameters, onKeypad = { focus.clearFocus() }, onDone = onDone)
        IconButton("plus", "Larger ${field.label.lowercase()}", { change(field.step) }, enabled = number != null, size = 34.dp)
        Box {
            IconButton("fx", "Expression for ${field.label.lowercase()}", { if (parameters.isEmpty() || letters) letters = !letters else choosing = true }, lit = letters, size = 32.dp)
            MenuPopup(choosing, { choosing = false }) {
                for (p in parameters) MenuItem(p) { choosing = false; onText(if (number != null || text.isBlank()) p else "$text$p") }
                MenuLine()
                MenuItem("Use the keyboard") { choosing = false; letters = true }
            }
        }
    }
    if (number == null && result != null && !result.isNaN()) Label("= ${Format.number(result)} ${field.unit}", Modifier.padding(start = 12.dp + LABEL, top = 2.dp), 11, c.dim)
}

/** Where each command of the marking menu is, clockwise from the top. */
val MENU_PLACES = listOf(0f to -58f, 104f to -58f, 86f to 0f, 104f to 58f, 0f to 58f, -104f to 58f, -86f to 0f, -104f to -58f)

/** Marking menu: the pen button, a right click, or its own button when there is no pen. */
@Composable
fun MarkingMenu(work: Workspace, actions: Actions, width: Float, height: Float) {
    val scene = work.scene
    val at = scene.menuAt ?: return
    val c = LocalPalette.current
    val x = at.x.coerceIn(156f, maxOf(156f, width - 156))
    val y = at.y.coerceIn(90f, maxOf(90f, height - 90))
    fun close() { scene.menuAt = null }
    BackHandler { close() }
    Box(Modifier.fillMaxSize().pointerInput(Unit) { detectTapGestures { close() } }) {
        Spacer(Modifier.at((x - 14).dp, (y - 14).dp).size(28.dp).border(2.dp, c.accent, CircleShape))
        for ((command, place) in (if (scene.sketch != null) actions.settings.sketchMenu else actions.settings.menu).zip(MENU_PLACES)) {
            if (command == Command.None) continue
            val enabled = command.enabled(work)
            Pressable({ close(); command.run(work, actions) }, Modifier.at((x + place.first - 48).dp, (y + place.second - 20).dp).size(96.dp, 40.dp), enabled, idle = c.panel, border = c.line) {
                Label(command.title, color = if (enabled) c.text else c.off)
            }
        }
    }
}
