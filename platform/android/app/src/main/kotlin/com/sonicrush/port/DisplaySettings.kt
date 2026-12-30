package com.sonicrush.port

/** Names form the settings.json key and the matching RUSH_ variable. Codes are
 * persisted rather than menu indices so choices can be added between entries. */
internal enum class DisplayOption(val title: String, val default: Int, vararg options: Pair<Int, String>) {
    WIDE("WIDESCREEN", 0, 0 to "OFF", 1 to "AUTO", 2 to "16:9", 3 to "16:10", 4 to "21:9"),
    CAMERA("CAMERA", 0, 0 to "ADAPTIVE", 1 to "DS", 2 to "CENTER"),
    ZOOM("STAGE ZOOM", 125, 100 to "1.00X", 125 to "1.25X", 150 to "1.50X", 175 to "1.75X", 200 to "2.00X"),
    BOSS_ZOOM("BOSS ZOOM", 100, 100 to "1.00X", 110 to "1.10X", 125 to "1.25X"),
    HUD_SCALE("HUD SCALE", 100, 75 to "75%", 100 to "100%", 125 to "125%", 150 to "150%",
        175 to "175%", 200 to "200%"),
    HUD_POSITION("POSITION", 0, 0 to "CLASSIC", 1 to "EDGES"),
    HUD_MODE("VISIBILITY", 0, 0 to "FULL", 1 to "MINIMAL", 2 to "HIDDEN");

    val key = name.lowercase()
    val choices = mapOf(*options)
}

internal data class DisplaySettings(
    val fill: Boolean = false,
    val fps120: Boolean = false,
    val dualScreen: Boolean = false,
    val stackedScreens: Boolean = false,
    private val selections: Map<DisplayOption, Int> = emptyMap()
) {
    val dualMode get() = when {
        !dualScreen -> 0
        stackedScreens -> 2
        else -> 1
    }
    val dualLabel get() = when (dualMode) {
        1 -> "SIDE BY SIDE"
        2 -> "STACKED"
        else -> "OFF"
    }
    fun nextLayout() = copy(dualScreen = dualMode != 2, stackedScreens = dualMode == 1)

    operator fun get(option: DisplayOption): Int =
        selections[option]?.takeIf { it in option.choices } ?: option.default

    fun label(option: DisplayOption) = option.choices.getValue(this[option])

    fun next(option: DisplayOption): DisplaySettings {
        val keys = option.choices.keys.toList()
        val code = keys[(keys.indexOf(this[option]) + 1) % keys.size]
        return copy(selections = selections + (option to code))
    }

    // Temporarily suppress incompatible modes without losing the user's preferences.
    val classic get() = !dualScreen && this[DisplayOption.WIDE] == 0
    val useFill get() = classic && fill

    fun nativeOptions() = buildMap {
        put("RUSH_120FPS", if (fps120) "1" else "0")
        put("RUSH_DUAL_SCREEN", dualMode.toString())
        for (option in DisplayOption.entries) {
            val code = if (dualScreen && option == DisplayOption.WIDE) 0 else this@DisplaySettings[option]
            put("RUSH_${option.name}", code.toString())
        }
    }

    /** Nominal stage viewport for the touch editor. Touch positions stay relative to the device. */
    fun previewAspect(deviceAspect: Float): Float = when {
        dualMode == 1 -> 8f / 3
        dualMode == 2 -> 2f / 3
        useFill -> deviceAspect
        else -> when (this[DisplayOption.WIDE]) {
            1 -> deviceAspect.coerceIn(4f / 3, 21f / 9)
            2 -> 16f / 9
            3 -> 16f / 10
            4 -> 21f / 9
            else -> 4f / 3
        }
    }
}
