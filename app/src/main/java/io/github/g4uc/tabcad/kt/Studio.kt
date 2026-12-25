package io.github.g4uc.tabcad.kt

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/** What a body can be made of in the Render mode; the same list with the same colours is in render/Paint.cpp. */
enum class Material(val title: String, val color: Int, val shine: Float) {
    Plastic("Plastic", 0xDBDEE0, 0.25f), Glossy("Glossy", 0xDBDEE0, 0.8f), Rubber("Rubber", 0x2E3033, 0.08f), Aluminium("Aluminium", 0xE6E8EA, 0.6f), Steel("Steel", 0xC3C6CA, 1f),
    Brass("Brass", 0xE6C878, 1f), Copper("Copper", 0xEFA585, 1f), Gold("Gold", 0xFFCF70, 1f), Glass("Glass", 0xDCEBEE, 0.9f), Wood("Wood", 0xC79A63, 0.15f);
    val id = name.lowercase()
    val metal get() = this in Aluminium..Gold
}

/** The material of one body, and its colour when it is not the usual one. As text: "steel" or "plastic c0392b". */
data class Paint(val material: Material, val color: Int? = null) {
    val shown get() = color ?: material.color
    override fun toString() = material.id + if (color == null) "" else " %06x".format(color)
    companion object {
        fun read(text: String): Paint? {
            val words = text.split(' ')
            return Paint(Material.entries.firstOrNull { it.id == words[0] } ?: return null, words.getOrNull(1)?.toIntOrNull(16))
        }
    }
}

/** The Render mode of a part: its bodies in a studio, with light, shadows and something behind them. */
class Studio(val part: Part) {
    var backdrop by mutableIntStateOf(0)
    var light by mutableFloatStateOf(0f) // degrees around the part
    var bright by mutableFloatStateOf(1f)
    var floor by mutableStateOf(true) // it catches the shadow
    /** Selected bodies; none stands for all of them. */
    var bodies by mutableStateOf(emptySet<String>())
    var own by mutableStateOf<Paint?>(null) // of a mesh, which has no browser that could tell it
    /** The picture is being made. */
    var making by mutableStateOf(false)

    fun read(v: FloatArray) { backdrop = v[0].toInt(); light = v[1]; bright = v[2]; floor = v[3] != 0f }
    /** The paint that all the selected bodies share */
    fun paint(): Paint? {
        if (part.isMesh) return own
        val all = part.browser.filter { it.kind == "body" && if (bodies.isEmpty()) it.visible else it.id in bodies }.map { it.paint }.distinct()
        return all.singleOrNull()?.let(Paint::read)
    }
    val about: String get() = when (bodies.size) {
        0 -> "Whole part"
        1 -> part.browser.firstOrNull { it.id in bodies }?.name ?: "1 body"
        else -> "${bodies.size} bodies"
    }

    companion object {
        val BACKDROPS = listOf("Studio" to 0xD9DCE0, "White" to 0xFFFFFF, "Dark" to 0x24262B, "Sky" to 0x8DB2D8, "Warm" to 0xEBCFAE, "None" to -1)
        val COLORS = listOf(0xF4F5F6, 0x9AA0A6, 0x26282B, 0xC0392B, 0xE67E22, 0xF1C40F, 0x27AE60, 0x16A085, 0x2980B9, 0x1F3A93, 0x8E44AD, 0xE57399)
    }
}
