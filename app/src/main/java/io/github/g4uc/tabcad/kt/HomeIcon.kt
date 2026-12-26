package io.github.g4uc.tabcad.kt

import android.graphics.Color

/**
 * The icons that the app can have on the home screen. Android shows only pictures that are in the APK, so there is one for each
 * 15 degrees of the colour wheel, a blue one and a white one, all made by local/icon/make.py. Each has an entry in the manifest.
 */
class HomeIcon(val name: String, val picture: Int) {
    val entry get() = if (name == "Blue") "MainActivity" else "Icon$name"

    companion object {
        private const val BLUE = 210 // its place on the wheel
        val all = listOf(
            HomeIcon("Blue", R.drawable.icon_blue), HomeIcon("000", R.drawable.icon_000), HomeIcon("015", R.drawable.icon_015), HomeIcon("030", R.drawable.icon_030),
            HomeIcon("045", R.drawable.icon_045), HomeIcon("060", R.drawable.icon_060), HomeIcon("075", R.drawable.icon_075), HomeIcon("090", R.drawable.icon_090),
            HomeIcon("105", R.drawable.icon_105), HomeIcon("120", R.drawable.icon_120), HomeIcon("135", R.drawable.icon_135), HomeIcon("150", R.drawable.icon_150),
            HomeIcon("165", R.drawable.icon_165), HomeIcon("180", R.drawable.icon_180), HomeIcon("195", R.drawable.icon_195), HomeIcon("225", R.drawable.icon_225),
            HomeIcon("240", R.drawable.icon_240), HomeIcon("255", R.drawable.icon_255), HomeIcon("270", R.drawable.icon_270), HomeIcon("285", R.drawable.icon_285),
            HomeIcon("300", R.drawable.icon_300), HomeIcon("315", R.drawable.icon_315), HomeIcon("330", R.drawable.icon_330), HomeIcon("345", R.drawable.icon_345),
            HomeIcon("White", R.drawable.icon_white),
        )
        /** The one whose colour is nearest */
        fun of(rgb: Int): HomeIcon {
            val hsv = FloatArray(3).also { Color.colorToHSV(rgb or (255 shl 24), it) }
            if (hsv[1] < 0.15f || hsv[2] < 0.1f) return all.last()
            val hue = Math.round(hsv[0] / 15) * 15 % 360
            return if (hue == BLUE) all.first() else all.first { it.name.toIntOrNull() == hue }
        }
    }
}
