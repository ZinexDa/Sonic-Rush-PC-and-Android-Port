package com.sonicrush.port

import org.junit.Assert.assertEquals
import org.junit.Test

class DisplaySettingsTest {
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
}
