package com.sonicrush.port

import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.zip.CRC32

class SaveStoreTest {
    @get:Rule val folder = TemporaryFolder()
    private val active by lazy { File(folder.root, "sonicrush.sav") }
    private val store by lazy { SaveStore(active, ::move) }

    // Windows JVM File.renameTo cannot overwrite. Emulate the same-directory
    // rename(2) contract of Android's libcore, also for fault injection tests.
    private fun move(from: File, to: File) {
        Files.move(from.toPath(), to.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
    }

    private fun offset(slot: Int) = 12 + slot * 800
    private fun slot(bytes: ByteArray, index: Int, counter: Int) {
        val base = offset(index)
        val buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        buffer.putInt(base + 4, counter)
        val crc = CRC32().apply { update(bytes, base + 4, 784) }
        buffer.putInt(base, crc.value.toInt())
    }

    private fun image(generation: Int = 0) = ByteArray(8012).also { bytes ->
        "sonic_rush_\u0000".toByteArray().copyInto(bytes)
        repeat(10) { slot(bytes, it, 0) }
        val first = generation % 5 * 2
        slot(bytes, first, generation)
        slot(bytes, first + 1, generation)
    }

    @Test fun exactLengthAndSignatureRequired() {
        val bytes = image()
        assertArrayEquals(bytes, SaveImage.read(bytes.inputStream()))
        for (size in listOf(0, 8011, 8013, 100000)) {
            val stream = bytes.copyOf(size).inputStream()
            assertThrows(SaveImage.Invalid::class.java) { SaveImage.read(stream) }
            assertEquals(maxOf(size - 8013, 0), stream.available())
        }
        bytes[11] = 1
        assertThrows(SaveImage.Invalid::class.java) { SaveImage.validate(bytes) }
    }

    @Test fun fallbackCopyAndPaddingMatchGame() {
        val bytes = image(7)
        bytes[offset(4) + 100] = 9 // first copy damaged
        bytes[offset(5) + 799] = 8 // outside checksum
        SaveImage.validate(bytes)
        bytes[offset(5)] = (bytes[offset(5)].toInt() xor 1).toByte()
        assertThrows(SaveImage.Invalid::class.java) { SaveImage.validate(bytes) }
        // A newer good pair supersedes the damaged pair.
        slot(bytes, 6, 8)
        SaveImage.validate(bytes)
    }

    @Test fun counterIsUnsignedAndFirstCopyTakesPriority() {
        val bytes = image(2)
        slot(bytes, 5, 51)
        SaveImage.validate(bytes) // higher counter in unused mirror
        slot(bytes, 2, -1) // 4294967295 in pair 1 is invalid
        assertThrows(SaveImage.Invalid::class.java) { SaveImage.validate(bytes) }
        slot(bytes, 0, -1) // tie chooses pair 0
        SaveImage.validate(bytes)
    }

    @Test fun badProgressRejectedEvenWithCorrectChecksum() {
        for (field in listOf(0x0c, 0x64, 0x0e, 0x66, 0x0f, 0x13, 0x6b, 0xd3, 0x1a9, 0x1d2, 0x310, 0x313)) {
            val bytes = image()
            bytes[offset(0) + field] = 0xfe.toByte()
            slot(bytes, 0, 0)
            assertThrows(SaveImage.Invalid::class.java) { SaveImage.validate(bytes) }
        }
    }

    @Test fun manualBackupAutoBackupRestoreAndIdenticalImport() {
        assertThrows(IOException::class.java) { store.backUp() }
        assertEquals(SaveStore.Result.CREATED, store.install(image(1)))
        store.backUp()
        assertArrayEquals(image(1), store.readBackup())
        assertEquals(SaveStore.Result.REPLACED, store.install(image(2)))
        assertEquals(SaveStore.Result.SAME, store.install(image(2)))
        assertArrayEquals(image(1), store.readBackup())
        assertArrayEquals(image(2), store.readSave())
        store.install(store.readBackup())
        assertArrayEquals(image(1), store.readSave())
        assertArrayEquals(image(2), store.readBackup())
    }

    @Test fun damagedCurrentPreservedWithoutOverwritingGoodBackup() {
        store.install(image(1))
        store.backUp()
        active.writeBytes(byteArrayOf(5, 7))
        assertThrows(SaveImage.Invalid::class.java) { store.backUp() }
        assertEquals(SaveStore.Result.PRESERVED_DAMAGED, store.install(image(2)))
        val broken = folder.root.listFiles()!!.single { it.extension == "damaged" }
        assertArrayEquals(byteArrayOf(5, 7), broken.readBytes())
        assertArrayEquals(image(1), store.readBackup())
        assertArrayEquals(image(2), store.readSave())
    }

    @Test fun badIncomingAndInUseLeaveBothFilesAlone() {
        store.install(image(1))
        store.install(image(2))
        assertThrows(SaveImage.Invalid::class.java) { store.install(ByteArray(8012)) }
        store.acquire().use {
            assertThrows(IOException::class.java) { store.install(image(3)) }
        }
        assertArrayEquals(image(2), store.readSave())
        assertArrayEquals(image(1), store.readBackup())
    }

    @Test fun failedRenameKeepsActiveAndRestoreSource() {
        store.install(image(1))
        store.install(image(2))
        for (target in listOf("sonicrush.sav.bak.pending", "sonicrush.sav")) {
            val faulty = SaveStore(active) { from, to ->
                if (to.name == target) throw IOException("Disk full")
                move(from, to)
            }
            assertThrows(IOException::class.java) { faulty.install(faulty.readBackup()) }
            assertArrayEquals(image(2), store.readSave())
            assertArrayEquals(image(1), store.readBackup())
            assertFalse(folder.root.listFiles()!!.any { it.extension in listOf("pending", "tmp") })
        }
    }

    @Test fun interruptedBackupPublishRecoveredOnNextRead() {
        store.install(image(1))
        store.install(image(2))
        val faulty = SaveStore(active) { from, to ->
            if (to.name == "sonicrush.sav.bak") throw IOException("Disk full")
            move(from, to)
        }
        assertThrows(IOException::class.java) { faulty.install(image(3)) }
        assertArrayEquals(image(3), store.readSave())
        assertArrayEquals(image(2), store.readBackup())
    }

    @Test fun gameLaunchAfterInterruptedRestorePreservesRestoreSource() {
        store.install(image(1))
        store.install(image(2))
        val faulty = SaveStore(active) { from, to ->
            if (to == active) throw IOException("Disk full")
            move(from, to)
        }
        assertThrows(IOException::class.java) { faulty.install(faulty.readBackup()) }
        store.acquire().use { active.writeBytes(image(3)) }
        assertArrayEquals(image(1), store.readBackup())
        assertArrayEquals(image(3), store.readSave())
    }

    @Test fun malformedStagedBackupCannotBlockPlayOrDisplaceGoodData() {
        store.install(image(1))
        store.install(image(2))
        File(folder.root, "sonicrush.sav.bak.pending").writeBytes(byteArrayOf(1, 2, 3))
        store.acquire().close()
        assertArrayEquals(image(1), store.readBackup())
        assertArrayEquals(image(2), store.readSave())
    }
}
