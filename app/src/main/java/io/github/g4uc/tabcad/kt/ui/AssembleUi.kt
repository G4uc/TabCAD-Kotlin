package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.key
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Bench
import io.github.g4uc.tabcad.kt.Choice
import io.github.g4uc.tabcad.kt.Command
import io.github.g4uc.tabcad.kt.Form
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.JointInfo
import io.github.g4uc.tabcad.kt.Output
import io.github.g4uc.tabcad.kt.Size
import io.github.g4uc.tabcad.kt.Workspace

/** The windows of the Assemble tab that are not about one step of the timeline. */
@Composable
fun BenchWindow(work: Workspace, bench: Bench, actions: Actions, modifier: Modifier) {
    BackHandler { work.closeBench() }
    key(bench) {
        Panel(modifier.width(286.dp)) {
            Heading(bench.tool.title.uppercase())
            if (!bench.ready) Note("Working…")
            else when (bench.tool) {
                Command.DriveJoints -> Drive(work, bench)
                Command.MotionLink -> Link(work, bench)
                Command.Interference -> Interference(work, bench)
                Command.PartsList -> PartsList(work, bench, actions)
                else -> Exploded(work, bench)
            }
        }
    }
}

@Composable
private fun Note(text: String) = Label(text, Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 11, LocalPalette.current.dim, lines = 4)

private fun choice(key: String, label: String, joints: List<JointInfo>) = Choice(key, label, joints.map { "${it.step}" to it.label })

@Composable
private fun Drive(work: Workspace, bench: Bench) {
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    val joint = bench.joint
    ChoiceRow(choice("joint", "Joint", bench.joints), "${bench.first}") { focus.clearFocus(); bench.first = it.toInt(); work.driveTo(null) }
    val leader = bench.joints.firstOrNull { it.step == joint?.leader }
    if (joint != null) key(joint) {
        Column(Modifier.heightIn(max = 380.dp).verticalScroll(rememberScrollState())) {
            for (m in joint.free) {
                val text = bench.values[m.key] ?: Format.number(m.value)
                val now = Form.number(text)
                Slider((now ?: m.value).toFloat().coerceIn(m.low.toFloat(), m.high.toFloat()), m.low.toFloat()..m.high.toFloat(), "${m.name} position", middle = 0f.coerceIn(m.low.toFloat(), m.high.toFloat())) {
                    val whole = if (m.angle || m.high - m.low > 20) Math.round(it).toDouble() else Math.round(it * 10) / 10.0
                    bench.values[m.key] = Format.number(whole.coerceIn(m.low, m.high))
                    work.driveTo(joint)
                }
                ValueRow(Size(m.key, m.name, "0", if (m.angle) 15.0 else 1.0, if (m.angle) "°" else "mm", flips = true), text, emptyList(), null, now == null || bench.error != null, { focus.clearFocus() }) { bench.values[m.key] = it; work.driveTo(joint) }
            }
        }
    }
    val error = bench.error
    if (error != null) Label(error, Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 12, c.warning, lines = 4)
    else if (bench.contact) Label("Stopped where parts of a contact set touch.", Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 12, c.accent, lines = 2)
    else Note(if (leader != null) "Its first motion follows ${leader.label}. Drive that joint to move both." else "Pull a slider. OK keeps the new place, Cancel puts everything back.")
    Buttons {
        DialogButton("OK", { focus.clearFocus(); work.keepDrive() }, primary = true, enabled = joint != null && bench.error == null && bench.values.values.all { Form.number(it) != null })
        DialogButton("Cancel", { work.closeBench() })
    }
}

@Composable
private fun Link(work: Workspace, bench: Bench) {
    val focus = LocalFocusManager.current
    val first = bench.joint
    val second = bench.joints.firstOrNull { it.step == bench.second }
    ChoiceRow(choice("first", "Joint 1", bench.joints), "${bench.first}") { bench.first = it.toInt(); bench.readLink() }
    if (first != null) ValueRow(Size("a", if (first.moves[0].angle) "Turns by" else "Goes by", "1", 1.0, if (first.moves[0].angle) "°" else "mm", flips = true), bench.a, emptyList(), null, Form.number(bench.a).let { it == null || it == 0.0 }, { focus.clearFocus() }) { bench.a = it }
    ChoiceRow(choice("second", "Joint 2", bench.joints), "${bench.second}") { bench.second = it.toInt(); bench.readLink() }
    if (second != null) ValueRow(second.moves[0].angle.let { Size("b", if (it) "Turns by" else "Goes by", "1", 1.0, if (it) "°" else "mm", flips = true) }, bench.b, emptyList(), null, Form.number(bench.b).let { it == null || it == 0.0 }, { focus.clearFocus() }) { bench.b = it }
    val linked = first != null && second != null && (first.leader == second.step || second.leader == first.step)
    val error = bench.error
    if (error != null) Label(error, Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), 12, LocalPalette.current.warning, lines = 4)
    else Note(if (linked) "These two are linked. OK changes how far they go." else "While one joint moves by the first number, the other one does by the second. A minus turns the direction. The later joint follows the earlier one.")
    Buttons {
        DialogButton("OK", { focus.clearFocus(); work.keepLink(false) }, primary = true, enabled = first != null && second != null && first !== second && listOf(bench.a, bench.b).all { (Form.number(it) ?: 0.0) != 0.0 })
        if (linked) DialogButton("Unlink", { work.keepLink(true) })
        DialogButton("Cancel", { work.closeBench() })
    }
}

@Composable
private fun Interference(work: Workspace, bench: Bench) {
    val c = LocalPalette.current
    Column(Modifier.heightIn(max = 380.dp).verticalScroll(rememberScrollState())) {
        for (r in bench.rows) Row(Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, top = 6.dp), Arrangement.SpaceBetween) {
            Label("${r[0]} and ${r[1]}", Modifier.weight(1f), lines = 2)
            Label("${Format.number(r[2].toDoubleOrNull() ?: 0.0)} mm³", Modifier.padding(start = 8.dp), color = c.warning, bold = true)
        }
    }
    Note(if (bench.rows.isEmpty()) "No parts are in each other." else "What these parts have in common is marked in the view.")
    Buttons { DialogButton("Close", { work.closeBench() }, primary = true) }
}

@Composable
private fun PartsList(work: Workspace, bench: Bench, actions: Actions) {
    val c = LocalPalette.current
    val part = work.current
    Row(Modifier.fillMaxWidth().padding(top = 8.dp).background(c.raised).padding(horizontal = 12.dp, vertical = 5.dp)) {
        Label("Part", Modifier.weight(1f), 11, c.dim)
        Label("Quantity", size = 11, color = c.dim)
    }
    Column(Modifier.heightIn(max = 380.dp).verticalScroll(rememberScrollState())) {
        for (r in bench.rows) {
            val inside = '.' in r[0]
            Row(Modifier.fillMaxWidth().padding(start = if (inside) 28.dp else 12.dp, end = 12.dp, top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                Label(r[0], Modifier.width(if (inside) 36.dp else 24.dp), color = c.dim)
                Column(Modifier.weight(1f)) {
                    Label(r[1], bold = !inside)
                    Label("${Format.number(r[3].toDoubleOrNull() ?: 0.0)} mm³" + if (r[4].isEmpty()) "" else ", ${r[4]}", size = 11, color = c.dim)
                }
                Label(r[2], Modifier.width(40.dp), bold = true, align = TextAlign.End)
            }
        }
    }
    Note(if (bench.rows.isEmpty()) "Nothing is shown." else "Equal parts are counted together. Hidden ones are left out.")
    Buttons {
        DialogButton("Save CSV…", { part?.let { actions.export(it, Output.Csv) } }, enabled = bench.rows.isNotEmpty() && part?.busy == false)
        DialogButton("Close", { work.closeBench() }, primary = true)
    }
}

@Composable
private fun Exploded(work: Workspace, bench: Bench) {
    Slider(bench.apart, 0f..2f, "Distance of the parts") { bench.apart = it; work.explodeTo() }
    Note("Only for looking, the parts stay where they are. A component goes as a whole.")
    Buttons {
        DialogButton("Fit", { work.scene.fit() })
        DialogButton("Close", { work.closeBench() }, primary = true)
    }
}

@Composable
private fun Buttons(content: @Composable () -> Unit) = Row(Modifier.fillMaxWidth().padding(12.dp), Arrangement.spacedBy(8.dp, Alignment.End)) { content() }
