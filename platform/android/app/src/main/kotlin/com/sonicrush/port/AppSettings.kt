package com.sonicrush.port

import android.content.Context
import android.util.AtomicFile
import org.json.JSONObject
import java.io.File
import java.io.IOException
import kotlin.math.roundToInt

internal data class AudioLevels(val music: Int = 100, val sfx: Int = 100)

/**
 * SDL exits its process on quit. Read one consistent snapshot when either the
 * launcher or the game opens, without a cross-process SharedPreferences cache.
 */
class AppSettings(context: Context) {
    private val file = AtomicFile(File(context.filesDir, "settings.json"))
    private val data = runCatching { JSONObject(file.readFully().decodeToString()) }.getOrElse {
        // Migrate the original app's preferences on the first save.
        val old = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        JSONObject(old.all)
    }
    val touchEnabled get() = data.optBoolean(KEY_TOUCH_ENABLED, true)
    internal val displaySettings get() = DisplaySettings(
        data.optBoolean(KEY_FILL_SCREEN, false),
        data.optBoolean("fps_120", false),
        data.optBoolean("dual_screen", false),
        data.optBoolean("stacked_screens", false),
        DisplayOption.entries.associateWith { data.optInt(it.key, it.default) }
    )
    internal val gamepad get() = GamepadBindings.parse(data.optString("gamepad", ""))
    val noMods get() = data.optBoolean("no_mods", false)
    internal val audio get() = AudioLevels(
        data.optInt("music_volume", 100).coerceIn(0, 100),
        data.optInt("sfx_volume", 100).coerceIn(0, 100)
    )

    private fun parsePositions(buttons: JSONObject?): Map<Control, Placement> {
        val positions = mutableMapOf<Control, Placement>()
        for (key in Control.entries) {
            val p = buttons?.optJSONObject(key.name) ?: continue
            val x = p.optDouble("x").toFloat().takeIf { it in 0f..1f }
            val y = p.optDouble("y").toFloat().takeIf { it in 0f..1f }
            val size = p.optInt("size", 100).coerceIn(Placement.MIN_SIZE, Placement.MAX_SIZE)
            positions[key] = Placement(x, y, size)
        }
        return positions
    }

    private fun encodePositions(positions: Map<Control, Placement>): JSONObject {
        val buttons = JSONObject()
        for ((key, p) in positions) {
            buttons.put(key.name, JSONObject().put("x", p.x?.toDouble())
                .put("y", p.y?.toDouble()).put("size", p.size))
        }
        return buttons
    }

    internal fun touchLayout(): TouchLayout {
        val opacity = data.optDouble(KEY_TOUCH_OPACITY, .55).takeIf { it.isFinite() } ?: .55
        return TouchLayout(
            parsePositions(data.optJSONObject("touch_layout")),
            (opacity.coerceIn(.1, 1.0) * 100).roundToInt(),
            parsePositions(data.optJSONObject("touch_layout_portrait"))
        )
    }

    fun saveNoMods(enabled: Boolean) {
        data.put("no_mods", enabled)
        write()
    }

    internal fun saveOptions(touchEnabled: Boolean, layout: TouchLayout, display: DisplaySettings,
                             audio: AudioLevels, gamepad: GamepadBindings) {
        data.put(KEY_TOUCH_ENABLED, touchEnabled)
            .put(KEY_TOUCH_OPACITY, layout.opacity / 100.0)
            .put("touch_layout", encodePositions(layout.positions))
            .put("touch_layout_portrait", encodePositions(layout.portraitPositions))
            .put(KEY_FILL_SCREEN, display.fill)
            .put("fps_120", display.fps120)
            .put("dual_screen", display.dualScreen)
            .put("stacked_screens", display.stackedScreens)
            .put("gamepad", gamepad.csv)
            .put("music_volume", audio.music)
            .put("sfx_volume", audio.sfx)
        for (option in DisplayOption.entries) data.put(option.key, display[option])
        write()
    }

    private fun write() {
        val output = file.startWrite()
        try {
            output.write(data.toString().encodeToByteArray())
            file.finishWrite(output)
        } catch (e: IOException) {
            file.failWrite(output)
            throw e
        }
    }

    companion object {
        private const val PREFS_NAME = "sonicrush_prefs"
        private const val KEY_TOUCH_ENABLED = "touch_enabled"
        private const val KEY_TOUCH_OPACITY = "touch_opacity"
        private const val KEY_FILL_SCREEN = "fill_screen"
    }
}
