package com.sonicrush.port

import java.io.Closeable
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.channels.OverlappingFileLockException

/** The game runs in a separate process. A stable sidecar stays locked across
 * atomic renames of the save itself and is released by the OS on process exit. */
private fun lockSave(active: File): Closeable {
    val stream = FileOutputStream(File(active.parentFile, active.name + ".lock"), true)
    try {
        val lock = try { stream.channel.tryLock() } catch (_: OverlappingFileLockException) { null }
        if (lock == null) throw IOException("Save data is in use. Close the game and try again.")
        return stream // closing the channel also releases its lock
    } catch (e: Exception) {
        stream.close()
        throw e
    }
}

internal class SaveStore(
    private val active: File,
    private val replaceFile: (File, File) -> Unit = { from, to ->
        // Same-directory rename replaces an existing file atomically on Android.
        if (!from.renameTo(to)) throw IOException("Could not update save data. Check free space and try again.")
    }
) {
    val backup = File(active.parentFile, active.name + ".bak")
    private val pending = File(active.parentFile, active.name + ".bak.pending")

    enum class Result { CREATED, SAME, REPLACED, PRESERVED_DAMAGED }

    fun readSave(): ByteArray = locked { read(active) }
    fun readBackup(): ByteArray = locked { read(backup) }

    fun backUp() = locked { write(backup, read(active)) }

    fun install(bytes: ByteArray): Result = locked {
        SaveImage.validate(bytes)
        if (!active.exists()) {
            write(active, bytes)
            return@locked Result.CREATED
        }

        val current = try {
            read(active)
        } catch (_: SaveImage.Invalid) {
            // Never displace a usable backup with a corrupt or truncated file.
            val damaged = File.createTempFile("sonicrush-", ".damaged", active.parentFile)
            FileOutputStream(damaged).use { output ->
                active.inputStream().use { it.copyTo(output) }
                output.fd.sync()
            }
            null
        }
        if (bytes.contentEquals(current)) return@locked Result.SAME

        // Keep the restore source intact until the replacement commits.
        if (current != null) write(pending, current)
        write(active, bytes)
        if (current == null) return@locked Result.PRESERVED_DAMAGED
        publishBackup()
        Result.REPLACED
    }

    private fun read(file: File): ByteArray {
        if (!file.exists()) throw IOException(
            if (file == backup) "No backup yet. Choose Backup Save first."
            else "No save yet. Play the game or import a .sav first."
        )
        return file.inputStream().use { SaveImage.read(it) }
    }

    private fun <T> locked(action: () -> T): T = acquire().use { action() }

    /** Recover under the same lock before either process can change the save. */
    fun acquire(): Closeable {
        val lock = lockSave(active)
        try {
            if (pending.exists()) {
                val previous = try {
                    read(pending)
                } catch (_: SaveImage.Invalid) {
                    // An interrupted or damaged backup must not prevent play.
                    val damaged = File.createTempFile("sonicrush-", ".damaged", active.parentFile)
                    replaceFile(pending, damaged)
                    return lock
                }
                if (active.length() == previous.size.toLong() && previous.contentEquals(active.readBytes())) {
                    if (!pending.delete()) throw IOException("Could not clean up the interrupted backup.")
                } else {
                    publishBackup()
                }
            }
            return lock
        } catch (e: Exception) {
            lock.close()
            throw e
        }
    }

    private fun publishBackup() {
        try {
            replaceFile(pending, backup)
        } catch (e: IOException) {
            throw IOException("Save replaced. Reopen Save Data to finish the backup.", e)
        }
    }

    private fun write(destination: File, bytes: ByteArray) {
        val temp = File.createTempFile("save-", ".tmp", destination.parentFile)
        try {
            FileOutputStream(temp).use {
                it.write(bytes)
                it.fd.sync()
            }
            replaceFile(temp, destination)
        } finally {
            temp.delete()
        }
    }
}
