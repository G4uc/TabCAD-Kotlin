package io.github.g4uc.tabcad.kt.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Format
import io.github.g4uc.tabcad.kt.Material
import io.github.g4uc.tabcad.kt.Paint
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.Studio
import io.github.g4uc.tabcad.kt.Workspace
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin


/** The toolbar of the Render mode */
@Composable
fun RenderRibbon(work: Workspace, studio: Studio, actions: Actions, modifier: Modifier) {
    val c = LocalPalette.current
    val now = studio.paint()
    Row(modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) {
        Group("MATERIAL") {
            for (m in Material.entries) Swatch(m.title, now?.material == m, !studio.part.busy, { work.paint(Paint(m)) }) { Ball(m, m.color, 32.dp) }
        }
        Divider()
        Group("BACKGROUND") {
            Studio.BACKDROPS.forEachIndexed { i, (name, rgb) ->
                Swatch(name, studio.backdrop == i, true, { studio.backdrop = i; work.studioChanged("backdrop $i") }) {
                    Canvas(Modifier.size(38.dp, 28.dp).border(1.dp, c.line, Rounded)) {
                        if (rgb >= 0) drawRect(solid(rgb))
                        else { for (x in 0..5) for (y in 0..3) drawRect(if ((x + y) % 2 == 0) Color(0xFFEEEEEE) else Color(0xFFC8C8C8), Offset(size.width * x / 6, size.height * y / 4), Size(size.width / 6, size.height / 4)) }
                    }
                }
            }
        }
        Divider()
        Group("INSPECT") { RibbonTool("section", "Section", work::toggleSection, !studio.part.busy, studio.part.section != null, 54.dp) }
        Divider()
        Group("PICTURE") {
            RibbonTool("picture", "Save", { work.savePicture() }, !studio.making, studio.making, 54.dp)
            RibbonTool("share", "Share", { work.sharePicture(actions::sharePicture) }, !studio.making, width = 54.dp)
        }
    }
}

@Composable
private fun Swatch(name: String, lit: Boolean, enabled: Boolean, onClick: () -> Unit, picture: @Composable () -> Unit) {
    val c = LocalPalette.current
    Pressable(onClick, Modifier.size(58.dp, 60.dp), enabled, lit, name, border = if (lit) c.accent else Color.Transparent) {
        Column(horizontalAlignment = Alignment.CenterHorizontally) {
            Box(Modifier.height(36.dp), Alignment.Center) { picture() }
            Label(name, size = 11, color = if (enabled) c.text else c.off)
        }
    }
}

/** A ball of this material */
@Composable
private fun Ball(m: Material, rgb: Int, size: Dp) = Canvas(Modifier.size(size)) {
    val color = solid(rgb)
    val r = this.size.minDimension / 2
    val light = Offset(center.x - r * 0.35f, center.y - r * 0.4f)
    if (m.metal) drawCircle(Brush.verticalGradient(0f to lerp(color, Color.White, 0.5f), 0.42f to color, 0.55f to lerp(color, Color.Black, 0.55f), 0.8f to lerp(color, Color.Black, 0.15f), 1f to lerp(color, Color.White, 0.2f)), r)
    else drawCircle(Brush.radialGradient(listOf(lerp(color, Color.White, 0.25f), color, lerp(color, Color.Black, 0.45f)), light, r * 1.9f), r, alpha = if (m == Material.Glass) 0.55f else 1f)
    if (m == Material.Wood) for (k in 1..3) drawCircle(lerp(color, Color.Black, 0.35f), r * k / 3.6f, Offset(center.x + r * 0.1f, center.y + r * 0.1f), style = Stroke(r * 0.07f))
    if (m.shine > 0.5f) drawCircle(Brush.radialGradient(listOf(Color.White, Color.White.copy(alpha = 0f)), light, r * 0.42f), r * 0.42f, light, alpha = m.shine)
    drawCircle(Color.Black.copy(alpha = 0.25f), r, style = Stroke(1f))
}

/** Colour and light of the Render mode */
@OptIn(ExperimentalFoundationApi::class)
@Composable
fun RenderWindow(work: Workspace, studio: Studio, settings: Settings, modifier: Modifier) {
    var mixing by rememberSaveable { mutableStateOf(false) }
    fun paint(rgb: Int) = work.paint(Paint(studio.paint()?.material ?: Material.Plastic, rgb))
    val c = LocalPalette.current
    val now = studio.paint()
    BackHandler { if (studio.bodies.isNotEmpty()) work.scene.clearSelection() else work.closeRender() }
    Panel(modifier.width(250.dp)) {
        Heading("RENDER")
        Column(Modifier.verticalScroll(rememberScrollState())) {
            Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                Glyph("block", c.dim, c.accent, 18.dp)
                Label(studio.about, Modifier.padding(start = 6.dp), bold = true)
            }
            Label(if (studio.bodies.isEmpty()) "Tap a body to change only that one." else "Tap beside the part to change all of it.", Modifier.padding(start = 12.dp, end = 12.dp, top = 2.dp), 11, c.dim)
            Label("Colour", Modifier.padding(start = 12.dp, top = 10.dp, bottom = 4.dp))
            for (row in Studio.COLORS.chunked(6) + settings.colors.chunked(6)) Row(Modifier.padding(horizontal = 8.dp)) {
                for (rgb in row) Pressable({ paint(rgb) }, Modifier.size(39.dp, 38.dp), !studio.part.busy, hint = "Colour %06x".format(rgb)) {
                    Spacer(Modifier.size(28.dp).background(solid(rgb), CircleShape).border(if (now?.color == rgb) 3.dp else 1.dp, if (now?.color == rgb) c.accent else c.line, CircleShape))
                }
            }
            Row(Modifier.padding(horizontal = 12.dp, vertical = 6.dp), Arrangement.spacedBy(6.dp)) {
                DialogButton("Own colour", { mixing = !mixing }, Modifier.weight(1f), primary = mixing)
                DialogButton("Usual colour", { now?.let { work.paint(Paint(it.material)) } }, Modifier.weight(1f), enabled = now?.color != null)
            }
            if (mixing) {
                val all = remember { BringIntoViewRequester() }
                LaunchedEffect(settings.colors.isEmpty()) { withFrameNanos {}; all.bringIntoView() } // on a low screen the hex code would be hidden below the wheel
                Column(Modifier.bringIntoViewRequester(all)) {
                    ColorMixer(now?.shown ?: 0x2980B9, !studio.part.busy) {
                        if (it !in Studio.COLORS) settings.colors = (listOf(it) + (settings.colors - it)).take(Settings.OWN_COLORS)
                        paint(it)
                    }
                }
            }
            Label("Light from", Modifier.padding(start = 12.dp, top = 6.dp))
            Slider(studio.light, -180f..180f, "Direction of the light", { work.studioChanged("light ${studio.light.toInt()}") }) { studio.light = Math.round(it).toFloat(); work.showStudio() }
            Label("Brightness", Modifier.padding(start = 12.dp, top = 2.dp))
            Slider(studio.bright, 0.4f..1.8f, "Brightness", { work.studioChanged("bright ${Format.number(studio.bright.toDouble())}") }) { studio.bright = Math.round(it * 20) / 20f; work.showStudio() }
            Toggle("Shadow on the ground", studio.floor) { studio.floor = !studio.floor; work.studioChanged("floor ${if (studio.floor) 1 else 0}") }
            Spacer(Modifier.height(6.dp))
        }
    }
}

/** A wheel for the hue and how strong it is, a slider for how light it is, and the hex code. [onColor] comes when the finger is lifted. */
@Composable
internal fun ColorMixer(rgb: Int, enabled: Boolean, onColor: (Int) -> Unit) {
    val c = LocalPalette.current
    val focus = LocalFocusManager.current
    var hsv by remember { mutableStateOf(toHsv(rgb)) }
    var text by remember { mutableStateOf("%06X".format(rgb)) }
    LaunchedEffect(rgb) { if (toRgb(hsv) != rgb) { hsv = toHsv(rgb); text = "%06X".format(rgb) } } // another body or a colour from above
    val change by rememberUpdatedState({ to: FloatArray -> hsv = to; text = "%06X".format(toRgb(to)) })
    val done by rememberUpdatedState({ if (enabled) onColor(toRgb(hsv)) })
    val now by rememberUpdatedState(hsv)
    Canvas(Modifier.padding(top = 4.dp).fillMaxWidth().height(150.dp).semantics { contentDescription = "Colour wheel" }.pointerInput(Unit) {
        fun at(p: Offset) {
            val x = p.x - size.width / 2f
            val y = p.y - size.height / 2f
            val hue = (Math.toDegrees(atan2(y.toDouble(), x.toDouble())).toFloat() + 360) % 360
            change(floatArrayOf(hue, (hypot(x, y) / (minOf(size.width, size.height) / 2f)).coerceAtMost(1f), now[2]))
        }
        awaitEachGesture {
            val down = awaitFirstDown()
            if (hypot(down.position.x - size.width / 2f, down.position.y - size.height / 2f) > minOf(size.width, size.height) * 0.58f) return@awaitEachGesture // beside the wheel the window can be scrolled
            down.consume()
            focus.clearFocus()
            at(down.position)
            drag(down.id) { it.consume(); at(it.position) }
            done()
        }
    }) {
        val r = size.minDimension / 2
        drawCircle(Brush.sweepGradient(List(7) { solid(toRgb(floatArrayOf(it * 60f % 360, 1f, 1f))) }), r)
        drawCircle(Brush.radialGradient(listOf(Color.White, Color.White.copy(alpha = 0f)), center, r), r)
        drawCircle(Color.Black.copy(alpha = 1 - hsv[2]), r)
        val turn = Math.toRadians(hsv[0].toDouble())
        val spot = Offset(center.x + (cos(turn) * hsv[1] * r).toFloat(), center.y + (sin(turn) * hsv[1] * r).toFloat())
        drawCircle(solid(toRgb(hsv)), 8.dp.toPx(), spot)
        drawCircle(Color.White, 8.dp.toPx(), spot, style = Stroke(2.5.dp.toPx()))
        drawCircle(Color.Black.copy(alpha = 0.6f), 9.5.dp.toPx(), spot, style = Stroke(1.dp.toPx()))
    }
    Slider(hsv[2], 0f..1f, "Lightness of the colour", { done() }) { change(floatArrayOf(hsv[0], hsv[1], it)) }
    Row(Modifier.padding(start = 12.dp, end = 12.dp, top = 2.dp, bottom = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Spacer(Modifier.size(30.dp).background(solid(toRgb(hsv)), CircleShape).border(1.dp, c.line, CircleShape))
        Label("Hex  #", Modifier.padding(start = 10.dp, end = 4.dp))
        fun read() = text.trim().removePrefix("#").let { if (it.length == 3) it.map { d -> "$d$d" }.joinToString("") else it }.takeIf { it.length == 6 }?.toIntOrNull(16)
        fun enter() { val typed = read(); if (typed == null) text = "%06X".format(toRgb(hsv)) else if (typed != toRgb(hsv) || typed != rgb) { hsv = toHsv(typed); text = "%06X".format(typed); if (enabled) onColor(typed) } }
        TextBox(text, { t -> text = t.filter { it.isLetterOrDigit() }.take(6) }, "Hex code of the colour", Modifier.weight(1f), "2980B9", { enter() }, { enter(); focus.clearFocus() })
    }
}
private fun toRgb(hsv: FloatArray) = android.graphics.Color.HSVToColor(hsv) and 0xFFFFFF
private fun toHsv(rgb: Int) = FloatArray(3).also { android.graphics.Color.colorToHSV(0xFF000000.toInt() or rgb, it) }
