package com.sonicrush.port

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class GamepadBindingsTest {
    @Test fun oldOrInvalidDataKeepsEveryAction() {
        for (input in listOf("", "1,2", "0,1,2,3,4,5,4,5,7", "0,1,2,3,4,5,4,5,5",
                             "0,1,2,3,4,5,4,5,x", "0,1,2,3,4,5,4,5,6,")) {
            assertEquals("0,1,2,3,4,5,4,5,6", GamepadBindings.parse(input).csv)
        }
    }

    @Test fun swapUniqueActionsAndReassignExtraTriggers() {
        val defaults = GamepadBindings.defaults
        assertEquals(2, defaults.swapWith(0, 2))
        val swapped = defaults.assign(0, 2)
        assertEquals("2,1,0,3,4,5,4,5,6", swapped.csv)
        assertNull(swapped.swapWith(6, 0))
        val extraJump = swapped.assign(6, 0)
        assertEquals("2,1,0,3,4,5,0,5,6", extraJump.csv)
        assertEquals(extraJump.csv, GamepadBindings.parse(extraJump.csv).csv)
        assertEquals("0,1,2,3,4,5,4,5,6", defaults.csv)
    }

    @Test fun everyChoiceCanBeSaved() {
        var bindings = GamepadBindings.defaults
        for (button in GamepadBindings.buttons.indices) {
            for (action in GamepadBindings.actions.indices) {
                bindings = bindings.assign(button, action)
                assertEquals(action, bindings[button])
                assertEquals(bindings.csv, GamepadBindings.parse(bindings.csv).csv)
            }
        }
    }
}
