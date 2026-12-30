package com.sonicrush.port

import org.junit.Assert.*
import org.junit.Test

class TouchLayoutTest {
    private val geometry = TouchGeometry(TouchLayout(), 1280f, 575f)
    private val pad = geometry.pad
    private val input = TouchInput(geometry)

    @Test fun centerStartsContinuousGestureThroughAllEightDirections() {
        assertTrue(input.begin(7, pad.x, pad.y))
        assertEquals(0, input.mask(7, pad.x, pad.y))
        // The bits must match the native controller, including the two diagonals
        // each side of a cardinal direction.
        val samples = listOf(
            Triple(1, 0, 2), Triple(1, 1, 10), Triple(0, 1, 8), Triple(-1, 1, 9),
            Triple(-1, 0, 1), Triple(-1, -1, 5), Triple(0, -1, 4), Triple(1, -1, 6)
        )
        for ((dx, dy, mask) in samples)
            assertEquals(mask, input.mask(7, pad.x + dx * pad.rx, pad.y + dy * pad.ry))
        assertEquals(0, input.mask(7, pad.x + 1, pad.y - 1))
        assertEquals(1, input.mask(7, pad.x - 30, pad.y))
    }

    @Test fun thumbCanStartInCornerAndSlidePastOuterEdge() {
        assertTrue(input.begin(3, pad.x + pad.rx, pad.y - pad.ry))
        assertEquals(2, input.mask(3, pad.x + 2 * pad.rx, pad.y))
        input.clear()
        assertEquals(0, input.mask(3, pad.x + 2 * pad.rx, pad.y))
        assertFalse(input.begin(3, 640f, 300f))
    }

    @Test fun jumpAndMoveStayIndependentWithEitherPointerFirst() {
        val a = geometry.buttons.getValue(Control.A)
        for (padFirst in listOf(false, true)) {
            if (padFirst) assertTrue(input.begin(12, pad.x, pad.y))
            assertTrue(input.begin(2, a.x, a.y))
            if (!padFirst) assertTrue(input.begin(12, pad.x, pad.y))
            assertEquals(18, input.mask(2, a.x, a.y) or input.mask(12, pad.x + 85, pad.y))
            input.end(2)
            assertEquals(1, input.mask(12, pad.x - 85, pad.y))
            input.end(12)
            assertEquals(0, input.mask(12, pad.x - 85, pad.y))
        }
    }

    @Test fun editedBoundsStayOnScreenAndScaleWithWindow() {
        for (key in Control.entries) {
            val changed = geometry.move(TouchLayout(), key, -10f, 2000f).resize(key, 999)
            assertEquals(160, changed[key].size)
            assertEquals(60, changed.resize(key, -1)[key].size)
            for ((w, h) in listOf(1280f to 575f, 1024f to 768f, 575f to 1280f)) {
                val b = TouchGeometry(changed, w, h).buttons.getValue(key)
                assertTrue(b.x - b.rx >= 0 && b.x + b.rx <= w)
                assertTrue(b.y - b.ry >= 0 && b.y + b.ry <= h)
            }
        }
        val moved = geometry.move(TouchLayout(), Control.PAD, 640f, 287.5f)
        val resized = TouchGeometry(moved, 1920f, 1080f)
        assertEquals(960f, resized.pad.x, .01f)
        assertEquals(540f, resized.pad.y, .01f)
        assertEquals(Control.PAD, resized.hit(960f, 540f))
    }

    @Test fun defaultButtonMappingMatchesNativeInput() {
        val bits = mapOf(Control.A to 16, Control.B to 64, Control.X to 32, Control.Y to 128,
            Control.START to 256, Control.L to 1024, Control.R to 512)
        for ((key, mask) in bits) {
            val b = geometry.buttons.getValue(key)
            assertTrue(input.begin(9, b.x, b.y))
            assertEquals(mask, input.mask(9, b.x, b.y))
            input.end(9)
        }
    }

    @Test fun portraitLayoutPlacesControlsInBottomDeckAndStaysIndependentOfLandscape() {
        val portrait = TouchGeometry(TouchLayout(), 1200f, 2670f)
        assertTrue(portrait.portrait)
        // Every default portrait button sits inside the bottom control deck (below 2:3 viewport ~1900px)
        for (b in portrait.buttons.values) {
            assertTrue("${b.key} top=${b.y - b.ry} overlaps gameplay", b.y - b.ry >= 1880f)
            assertTrue("${b.key} out of horizontal bounds", b.x - b.rx >= 0f && b.x + b.rx <= 1200f)
            assertTrue("${b.key} out of vertical bounds", b.y + b.ry <= 2670f)
        }
        // Moving or resizing a button in portrait leaves landscape untouched, and vice versa.
        val editedPortrait = portrait.move(TouchLayout(), Control.A, 900f, 2200f).resize(Control.A, 130, portrait = true)
        assertEquals(100, editedPortrait.get(Control.A, portrait = false).size)
        assertNull(editedPortrait.get(Control.A, portrait = false).x)
        assertEquals(130, editedPortrait.get(Control.A, portrait = true).size)
        assertEquals(900f / 1200f, editedPortrait.get(Control.A, portrait = true).x!!, .001f)
        // Resetting portrait clears portrait overrides while preserving landscape overrides.
        val both = editedPortrait.resize(Control.PAD, 120, portrait = false)
        val afterReset = both.reset(portrait = true)
        assertEquals(100, afterReset.get(Control.A, portrait = true).size)
        assertEquals(120, afterReset.get(Control.PAD, portrait = false).size)
    }
}
