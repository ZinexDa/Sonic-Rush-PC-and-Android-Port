package com.sonicrush.port

import org.junit.Assert.*
import org.junit.Test

class MenuBackgroundTest {
    private fun sample() = ByteArray(528 + 256 * 192).apply {
        "MNBG".toByteArray().copyInto(this)
        this[5] = 1
        this[6] = 192.toByte()
        this[18] = 31
        this[527] = 124
        this[529] = 1
        this[530] = 255.toByte()
    }

    @Test fun paletteAndTransparency() {
        val colors = decodeMenuBackground(sample())!!
        assertEquals(256 * 192, colors.size)
        assertEquals(0, colors[0])
        assertEquals(0xffff0000.toInt(), colors[1])
        assertEquals(0xff0000ff.toInt(), colors[2])
    }

    @Test fun rejectInvalidInputs() {
        assertNull(decodeMenuBackground(ByteArray(0)))
        for (i in listOf(0, 4, 6)) assertNull(decodeMenuBackground(sample().apply { this[i] = 2 }))
    }
}
