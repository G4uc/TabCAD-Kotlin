package io.github.g4uc.tabcad.kt.ui

import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import io.github.g4uc.tabcad.kt.Settings
import io.github.g4uc.tabcad.kt.trace

/** How far the window at the right was moved from its usual place, in dp. All these windows share it, and it is kept. */
class WindowPlace(private val settings: Settings) {
    var shift by mutableStateOf(Offset(settings.windowX, settings.windowY)); private set
    var least = Offset.Zero // how far the edges of the view let it go
    var most = Offset.Zero
    private val real get() = Offset(shift.x.coerceIn(least.x, most.x), shift.y.coerceIn(least.y, most.y))
    val moved by derivedStateOf { shift != Offset.Zero } // so that nothing is composed again while the window follows the finger
    fun move(by: Offset) { shift += by }
    fun settle(at: Offset = real) {
        shift = if (at.getDistance() < 12) Offset.Zero else at
        settings.windowX = shift.x
        settings.windowY = shift.y
        trace("window at ${shift.x.toInt()} ${shift.y.toInt()}")
    }
}
val LocalWindowPlace = compositionLocalOf<WindowPlace?> { null }

/** The heading of such a window moves it; a double tap brings it back. */
fun Modifier.movesWindow(place: WindowPlace?): Modifier = if (place == null) this else this
    .pointerInput(place) {
        awaitEachGesture {
            val finger = awaitFirstDown(requireUnconsumed = false).id
            var far = Offset.Zero
            var moving = false
            while (true) {
                val now = awaitPointerEvent().changes.firstOrNull { it.id == finger } ?: break
                far += now.positionChange()
                if (!moving && (!now.pressed || far.getDistance() < 4.dp.toPx())) { if (now.pressed) continue else break }
                moving = true
                now.consume()
                place.move(Offset(far.x.toDp().value, far.y.toDp().value)) // the first time also the way until here, so that it stays under the finger
                far = Offset.Zero
                if (!now.pressed) break // only now, because Android guesses ahead while a finger moves and corrects it here
            }
            if (moving) place.settle()
        }
    }
    .pointerInput(place) { detectTapGestures(onDoubleTap = { place.settle(Offset.Zero) }) }

/** Puts a window to the right, [top] below the upper edge, or where it was moved to. It never leaves the view. On a phone it begins at the bottom, so that the middle stays free. */
@Composable
fun SideWindow(place: WindowPlace, top: Dp, window: @Composable () -> Unit) {
    Layout({ CompositionLocalProvider(LocalWindowPlace provides place, content = window) }, Modifier.fillMaxSize()) { items, space ->
        val edge = 8.dp.roundToPx()
        val above = top.roundToPx()
        val all = items.map { it.measure(Constraints(maxWidth = space.maxWidth, maxHeight = (space.maxHeight - above - edge).coerceAtLeast(0))) }
        layout(space.maxWidth, space.maxHeight) {
            for (it in all) {
                val home = space.maxWidth - it.width - edge
                val start = if (space.maxWidth < 600.dp.roundToPx()) (space.maxHeight - it.height - 60.dp.roundToPx()).coerceAtLeast(above) else above
                val right = (space.maxWidth - it.width).coerceAtLeast(0)
                val low = (space.maxHeight - 48.dp.roundToPx()).coerceAtLeast(0)
                val x = (home + place.shift.x.dp.roundToPx()).coerceIn(0, right)
                val y = (start + place.shift.y.dp.roundToPx()).coerceIn(0, low)
                place.least = Offset((-home).toDp().value, (-start).toDp().value)
                place.most = Offset((right - home).toDp().value, (low - start).toDp().value)
                it.placeWithLayer(x, y) // drawn once and only shifted
            }
        }
    }
}
