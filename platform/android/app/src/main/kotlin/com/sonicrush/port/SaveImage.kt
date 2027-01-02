package com.sonicrush.port

import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.EOFException
import java.io.IOException
import java.io.InputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

/** Raw port image. Never reserialize the slots or their unused padding. */
internal object SaveImage {
    private val signature = "sonic_rush_\u0000".toByteArray(Charsets.US_ASCII)
    private const val STRIDE = 0x320
    const val SIZE = 12 + 10 * STRIDE
    private const val MAX_IMPORT_SIZE = 524_288 + 512
    private const val MAX_FOOTER_SIZE = 512
    private val desmumeFooter =
        "|<--Snip above here to create a raw sav by excluding this DeSmuME savedata footer:"
            .toByteArray(Charsets.US_ASCII)
    private const val SIZE_ERROR =
        "Choose a valid Sonic Rush .sav or .dsv save file (PC, Android, or Nintendo DS)."

    class Invalid(message: String) : IOException(message)

    // Providers can report an unknown file size. Read at most SIZE + 1 bytes.
    fun read(input: InputStream): ByteArray {
        val bytes = ByteArray(SIZE)
        try {
            DataInputStream(input).readFully(bytes)
        } catch (_: EOFException) {
            throw Invalid(SIZE_ERROR)
        }
        if (input.read() != -1) throw Invalid(SIZE_ERROR)
        validate(bytes)
        return bytes
    }

    /**
     * Read and normalize a user-selected .sav or .dsv import stream. Accepts
     * exact 8,012-byte port saves, 0x00/0xFF-padded Nintendo DS emulator saves,
     * and DeSmuME .dsv files up to 524,800 bytes, returning the 8,012-byte image.
     */
    fun readImport(input: InputStream): ByteArray {
        val out = ByteArrayOutputStream(SIZE)
        val buffer = ByteArray(8192)
        while (out.size() <= MAX_IMPORT_SIZE) {
            val remaining = MAX_IMPORT_SIZE + 1 - out.size()
            val read = input.read(buffer, 0, minOf(buffer.size, remaining))
            if (read == -1) break
            out.write(buffer, 0, read)
        }
        return normalizeImport(out.toByteArray())
    }

    fun normalizeImport(bytes: ByteArray): ByteArray {
        if (bytes.size < SIZE || bytes.size > MAX_IMPORT_SIZE) throw Invalid(SIZE_ERROR)
        if (!hasValidTrailer(bytes, SIZE)) throw Invalid(SIZE_ERROR)
        val core = bytes.copyOf(SIZE)
        validate(core)
        return core
    }

    private fun hasValidTrailer(bytes: ByteArray, start: Int): Boolean {
        if (bytes.size == start) return true
        val footerAt = indexOf(bytes, desmumeFooter, start)
        if (footerAt >= 0) {
            val end = footerAt + desmumeFooter.size
            val term = if (end < bytes.size) bytes[end].toInt() and 0xff else -1
            return (term == 0x00 || term == '|'.code) &&
                bytes.size - footerAt <= MAX_FOOTER_SIZE &&
                isPadding(bytes, start, footerAt)
        }
        return isPadding(bytes, start, bytes.size)
    }

    private fun isPadding(bytes: ByteArray, from: Int, to: Int): Boolean {
        for (i in from until to) {
            val v = bytes[i].toInt() and 0xff
            if (v != 0x00 && v != 0xff) return false
        }
        return true
    }

    private fun indexOf(haystack: ByteArray, needle: ByteArray, start: Int): Int {
        val limit = haystack.size - needle.size
        outer@ for (i in start..limit) {
            for (j in needle.indices) {
                if (haystack[i + j] != needle[j]) continue@outer
            }
            return i
        }
        return -1
    }

    fun validate(bytes: ByteArray) {
        if (bytes.size != SIZE) throw Invalid(SIZE_ERROR)
        if (!signature.indices.all { bytes[it] == signature[it] })
            throw Invalid("This file does not have the Sonic Rush save signature.")

        val data = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        fun u32(at: Int) = data.getInt(at).toLong() and 0xffff_ffffL
        fun valid(at: Int) = CRC32().apply { update(bytes, at + 4, 0x310) }.value == u32(at)

        // SaveData_SelectLatestSlot: use the first good copy, or the second
        // counter even if both failed. A corrupt newest pair must fail closed.
        var counter = -1L
        var latest = 0
        var index = 0
        for (pair in 0 until 5) {
            val first = signature.size + pair * 2 * STRIDE
            val slot = if (valid(first)) first else first + STRIDE
            val count = u32(slot + 4)
            if (count > counter) {
                counter = count
                latest = slot
                index = pair
            }
        }
        if (!valid(latest) || ((counter - index) and 0xffff_ffffL) % 5 != 0L)
            throw Invalid("The latest save failed its checksum or slot check.")

        // Match SaveData_Validate. Refuse progress the game would normalize.
        fun u8(offset: Int) = data.get(latest + offset).toInt() and 255
        fun u16(offset: Int) = data.getShort(latest + offset).toInt() and 65535
        fun checkField(ok: Boolean) {
            if (!ok) throw Invalid("This save contains invalid progress or records.")
        }
        checkField(u16(0x0c) <= 26 && u16(0x64) <= 28)
        checkField(u8(0x0e) <= 99 && u8(0x66) <= 99 && u8(0x0f) < 128)
        for (start in intArrayOf(0x10, 0x68)) {
            repeat(21) { checkField(u32(latest + start + it * 4) <= 999999) }
        }
        fun checkTimes(start: Int, count: Int) {
            repeat(count) {
                val time = u16(start + it * 2)
                checkField(time == 0xffff || time <= 36000)
            }
        }
        checkTimes(0xd2, 105)
        checkTimes(0x1a8, 20)
        repeat(3) { checkField(u8(0x1d0 + it) <= 99) }
        repeat(10) { opponent ->
            val nameLength = 0x1d4 + opponent * 0x20 + 0x1c
            checkField(u8(nameLength) <= 10)
            repeat(3) { checkField(u8(nameLength + 1 + it) <= 99) }
        }
    }
}
