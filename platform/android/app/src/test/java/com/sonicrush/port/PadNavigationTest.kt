package com.sonicrush.port

import com.sonicrush.port.PadAction.*
import org.junit.Assert.*
import org.junit.Test

class PadNavigationTest {
    private val pad = PadDirection()
    private fun stick(x: Float, y: Float, id: Int = 4) = pad.motion(id, x, y, 0f, 0f)

    @Test fun hysteresisRejectsDriftAndKeepsOneDirectionAcrossDiagonal() {
        assertFalse(stick(.42f, .2f))
        assertTrue(stick(.7f, .2f))
        assertEquals(RIGHT, pad.held)
        assertFalse(stick(.51f, .54f))
        assertFalse(stick(.38f, .35f))
        assertTrue(stick(.5f, .74f))
        assertEquals(DOWN, pad.held)
        assertTrue(stick(.15f, .27f))
        assertNull(pad.held)
        assertFalse(stick(.05f, .51f))
    }

    @Test fun hatOverridesStickAndDuplicateKeysDoNotMoveTwice() {
        assertTrue(pad.motion(3, .9f, 0f, 0f, -1f))
        assertEquals(UP, pad.held)
        assertFalse(pad.key(3, UP, true))
        assertFalse(pad.key(3, UP, true))
        assertFalse(pad.motion(3, 0f, 0f, 0f, 0f))
        assertTrue(pad.key(3, UP, false))
        assertNull(pad.held)
        assertTrue(pad.key(3, LEFT, true))
        assertFalse(pad.motion(3, 0f, 0f, -1f, 0f))
        assertFalse(pad.key(3, LEFT, false))
        assertEquals(LEFT, pad.held)
        assertTrue(pad.motion(3, 0f, 0f, 0f, 0f))
    }

    @Test fun releaseFromOtherPadAndDisconnectDoNotLeakInput() {
        assertTrue(stick(-1f, 0f))
        assertFalse(stick(0f, 0f, id = 9))
        assertEquals(LEFT, pad.held)
        assertTrue(pad.key(9, RIGHT, true))
        assertFalse(pad.key(4, RIGHT, false))
        assertEquals(RIGHT, pad.held)
        pad.clear()
        assertNull(pad.held)
        assertFalse(stick(.81f, Float.NaN))
    }

    @Test fun optionColumnsAreConnectedButListsStopAtTheirEnds() {
        val touch = MenuSpot("touch", 1, 234)
        val edit = MenuSpot("edit", 1, 403)
        val fill = MenuSpot("fill", 1, 570)
        val save = MenuSpot("save", 1, 733)
        val audio = MenuSpot("audio", 0, 369)
        val transfer = MenuSpot("saveData", 0, 547)
        val logs = MenuSpot("logs", 0, 725)
        val choices = listOf(audio, transfer, logs, touch, edit, fill, save)
        assertEquals(edit, touch.next(choices, DOWN))
        assertEquals(audio, edit.next(choices, LEFT))
        assertEquals(transfer, audio.next(choices, DOWN))
        assertEquals(transfer, fill.next(choices, LEFT))
        assertEquals(logs, transfer.next(choices, DOWN))
        assertEquals(save, logs.next(choices, RIGHT))
        assertNull(save.next(choices, DOWN))
        assertNull(touch.next(choices, UP))
    }

    @Test fun audioSlidersLeadToDoneAndBack() {
        val music = MenuSpot("MUSIC", 1, 245)
        val sfx = MenuSpot("SFX", 1, 478)
        val done = MenuSpot("DONE", 1, 725)
        val choices = listOf(music, sfx, done)
        assertNull(music.next(choices, UP))
        assertEquals(sfx, music.next(choices, DOWN))
        assertEquals(done, sfx.next(choices, DOWN))
        assertEquals(sfx, done.next(choices, UP))
        assertEquals(music, sfx.next(choices, UP))
    }

    @Test fun modRowsAndSwitchesWorkBeyondVisibleAreaAndAcrossErrorRows() {
        val global = MenuSpot("skip", 1, 247)
        val rows = (0..24).map { MenuSpot("item$it", 1, 451 + 156 * it) }
        val switches = rows.map { MenuSpot("toggle" + it.id, 2, it.row) }
        val zip = MenuSpot("zip", 0, 247)
        val folder = MenuSpot("folder", 0, 451)
        val choices = rows + (switches - switches[7]) + listOf(global, zip, folder)
        assertEquals(global, zip.next(choices, RIGHT))
        assertEquals(rows[0], folder.next(choices, RIGHT))
        assertEquals(rows[0], global.next(choices, DOWN))
        assertEquals(switches[0], rows[0].next(choices, RIGHT))
        assertEquals(global, switches[0].next(choices, UP))
        assertEquals(rows[7], switches[6].next(choices, DOWN))
        assertNull(rows[7].next(choices, RIGHT))
        assertEquals(switches[23], switches[24].next(choices, UP))
        assertEquals(rows[23], switches[23].next(choices, LEFT))
    }
}
