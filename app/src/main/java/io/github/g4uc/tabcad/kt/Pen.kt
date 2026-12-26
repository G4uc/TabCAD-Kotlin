package io.github.g4uc.tabcad.kt

import android.os.Build
import android.view.InputDevice
import android.view.MotionEvent

/**
 * The pen that was used last: whose it is and what it has shown that it can do. Android does not tell what a pen can do,
 * so that is learnt from its events.
 */
data class Pen(val maker: String, val hovers: Boolean = false, val button: Boolean = false, val eraser: Boolean = false, val pressure: Boolean = false, val tilt: Boolean = false) {
    val isSamsung get() = maker.startsWith("samsung", true)
    /** The S Pen always has one; of others it is known when it was pressed. */
    val hasButton get() = button || isSamsung
    /** These send the keys Page Up and Page Down for their buttons. */
    val sendsPageKeys get() = listOf("xiaomi", "redmi", "poco").any { maker.startsWith(it, true) }
    val about get() = (if (isSamsung) "Samsung S Pen" else maker.replaceFirstChar { it.uppercase() }) + ": " +
        listOf(hovers to "hover", hasButton to "button", eraser to "eraser", pressure to "pressure", tilt to "tilt").filter { it.first }.joinToString { it.second }.ifEmpty { "tip only" }
    val text get() = listOf(hovers, button, eraser, pressure, tilt).joinToString("") { if (it) "1" else "0" } + maker

    /** What it has shown with this event too; the same object when that is nothing new. */
    fun after(e: MotionEvent, i: Int): Pen {
        val hover = e.actionMasked in listOf(MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE)
        val now = Pen(maker, hovers || hover, button || isPressed(e), eraser || e.getToolType(i) == MotionEvent.TOOL_TYPE_ERASER,
            pressure || !hover && e.getPressure(i).let { it > 0.01f && it < 0.99f }, tilt || e.getAxisValue(MotionEvent.AXIS_TILT, i) > 0.02f)
        return if (now == this) this else now
    }

    companion object {
        fun read(text: String?) = text?.takeIf { it.length >= 5 }?.let { Pen(it.drop(5), it[0] == '1', it[1] == '1', it[2] == '1', it[3] == '1', it[4] == '1') }
        /** A pen that writes on the tablet itself is known by the tablet, another one by its own name. */
        fun makerOf(device: InputDevice?) = (if (device != null && device.isExternal) device.name else Build.MANUFACTURER).orEmpty().ifBlank { "Pen" }
        fun isPen(type: Int) = type == MotionEvent.TOOL_TYPE_STYLUS || type == MotionEvent.TOOL_TYPE_ERASER
        /** Its first pointer that is a pen, or -1. Some screens tell of the pen and the fingers in the same event. */
        fun indexIn(e: MotionEvent) = (0 until e.pointerCount).firstOrNull { isPen(e.getToolType(it)) } ?: -1
        /** Older drivers call the buttons of a pen like those of a mouse. */
        fun isPressed(e: MotionEvent) = e.buttonState and (MotionEvent.BUTTON_STYLUS_PRIMARY or MotionEvent.BUTTON_STYLUS_SECONDARY or MotionEvent.BUTTON_SECONDARY or MotionEvent.BUTTON_TERTIARY) != 0
    }
}
