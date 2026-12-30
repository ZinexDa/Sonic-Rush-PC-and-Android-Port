package com.sonicrush.port

import org.junit.Assert.assertEquals
import org.junit.Test

class DisplaySettingsTest {
    @Test fun firstLaunchShowsOffAndStartsWithOneScreen() {
        val defaults = DisplaySettings()
        assertEquals("OFF", defaults.dualLabel)
        assertEquals(0, defaults.dualMode)
        assertEquals(mapOf(
            "RUSH_120FPS" to "0", "RUSH_DUAL_SCREEN" to "0", "RUSH_WIDE" to "0",
            "RUSH_CAMERA" to "0", "RUSH_ZOOM" to "125", "RUSH_BOSS_ZOOM" to "100",
            "RUSH_HUD_SCALE" to "100", "RUSH_HUD_POSITION" to "0", "RUSH_HUD_MODE" to "0"
        ), defaults.nativeOptions())
    }

    @Test fun cycleLayoutsPreservesOtherOptions() {
        val off = DisplaySettings(fill = true, fps120 = true)
        val side = off.nextLayout()
        val stacked = side.nextLayout()
        assertEquals(0, off.dualMode)
        assertEquals(1, side.dualMode)
        assertEquals(2, stacked.dualMode)
        assertEquals(off.copy(dualScreen = true), side)
        assertEquals(off, stacked.nextLayout())
        assertEquals(0, off.copy(stackedScreens = true).dualMode)
    }

    @Test fun choicesRoundTripAndInvalidValuesFallBackIndividually() {
        for (option in DisplayOption.entries) {
            var settings = DisplaySettings()
            val seen = mutableSetOf<Int>()
            repeat(option.choices.size) {
                val value = settings[option]
                seen.add(value)
                assertEquals(option.choices[value], settings.label(option))
                assertEquals(value.toString(), settings.nativeOptions()["RUSH_${option.name}"])
                settings = settings.next(option)
            }
            assertEquals(option.choices.keys, seen)
            assertEquals(option.default, settings[option])
        }
        val saved = mapOf(DisplayOption.ZOOM to 150, DisplayOption.CAMERA to 2,
            DisplayOption.WIDE to -1, DisplayOption.HUD_SCALE to 400, DisplayOption.BOSS_ZOOM to 101)
        val loaded = DisplaySettings(selections = saved)
        assertEquals("1.50X", loaded.label(DisplayOption.ZOOM))
        assertEquals("CENTER", loaded.label(DisplayOption.CAMERA))
        assertEquals("OFF", loaded.label(DisplayOption.WIDE))
        assertEquals("100%", loaded.label(DisplayOption.HUD_SCALE))
        assertEquals("1.00X", loaded.label(DisplayOption.BOSS_ZOOM))
    }

    @Test fun dualAndWideTemporarilyOverrideFillWithoutChangingTheSavedChoices() {
        val original = DisplaySettings(fill = true, fps120 = true)
        val wide = original.next(DisplayOption.WIDE).next(DisplayOption.WIDE)
        assertEquals(false, wide.useFill)
        assertEquals("2", wide.nativeOptions()["RUSH_WIDE"])
        val dual = wide.nextLayout()
        assertEquals(false, dual.useFill)
        assertEquals("0", dual.nativeOptions()["RUSH_WIDE"])
        assertEquals("16:9", dual.label(DisplayOption.WIDE))
        val single = dual.nextLayout().nextLayout()
        assertEquals(wide, single)
        assertEquals(true, single.next(DisplayOption.WIDE).next(DisplayOption.WIDE).next(DisplayOption.WIDE).useFill)
    }

    @Test fun touchPreviewRespectsFixedAndAutomaticAspectRatios() {
        val base = DisplaySettings()
        val auto = base.next(DisplayOption.WIDE)
        val fixed = auto.next(DisplayOption.WIDE)
        assertEquals(4f/3, base.previewAspect(2f), .001f)
        assertEquals(2f, base.copy(fill = true).previewAspect(2f), .001f)
        assertEquals(2f, auto.previewAspect(2f), .001f)
        assertEquals(4f/3, auto.previewAspect(1f), .001f)
        assertEquals(21f/9, auto.previewAspect(3f), .001f)
        assertEquals(16f/9, fixed.previewAspect(2f), .001f)
        assertEquals(8f/3, fixed.nextLayout().previewAspect(2f), .001f)
        assertEquals(2f/3, fixed.nextLayout().nextLayout().previewAspect(2f), .001f)
    }

    @Test fun widescreenModesPersistAndSurviveDualScreenToggle() {
        var settings = DisplaySettings()
        for (expectedCode in listOf(1, 2, 3, 4)) {
            settings = settings.next(DisplayOption.WIDE)
            assertEquals(expectedCode, settings[DisplayOption.WIDE])
            assertEquals(expectedCode.toString(), settings.nativeOptions()["RUSH_WIDE"])
            // Simulate round-trip through persisted map (as in AppSettings settings.json)
            val saved = DisplayOption.entries.associateWith { settings[it] }
            val reloaded = DisplaySettings(settings.fill, settings.fps120, settings.dualScreen, settings.stackedScreens, saved)
            assertEquals(expectedCode, reloaded[DisplayOption.WIDE])
            assertEquals(settings.nativeOptions(), reloaded.nativeOptions())
        }
    }
}
