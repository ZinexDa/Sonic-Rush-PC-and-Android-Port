package com.sonicrush.port

import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import java.io.File
import java.io.FileOutputStream
import java.io.IOException

/**
 * Kotlin JNI bridge to the native pure-C ROM importer library (platform/importer/).
 *
 * Streams directly from Android's SAF file descriptor via pread() when seekable
 * (zero ROM copy), with automatic cache-file fallback for non-seekable cloud URIs.
 * Runs the entire conversion pipeline in C11 and writes .import_ok on success.
 */
object RomImporterBridge {

    fun interface ProgressListener {
        /** Return true to request cancellation. current is 0..total (0..1000 permille). */
        fun onProgress(stage: String, current: Int, total: Int, item: String): Boolean
    }

    data class ImportResult(
        val code: Int,
        val message: String
    ) {
        val isSuccess: Boolean get() = code == 0
    }

    private val loaded: Boolean = try {
        System.loadLibrary("srdc_importer_jni")
        true
    } catch (_: UnsatisfiedLinkError) {
        false
    }

    @JvmStatic
    private external fun nativeImportNdsFd(
        fd: Int,
        romSize: Long,
        outDiscDir: String,
        verifySha1: Boolean,
        listener: ProgressListener?
    ): Int

    @JvmStatic
    private external fun nativeErrorMessage(code: Int): String

    @JvmStatic
    private external fun nativeLauncherArt(root: String): ByteArray?

    internal fun launcherArt(context: Context): ByteArray? =
        if (loaded) nativeLauncherArt(AssetManagerHelper.getDiscDir(context).absolutePath) else null

    @Throws(IOException::class)
    fun importNdsFromUri(
        ctx: Context,
        romUri: Uri,
        verifySha1: Boolean = true,
        listener: ProgressListener? = null
    ): ImportResult {
        if (!loaded) {
            return ImportResult(-1, "Native importer library failed to load")
        }
        val outDir = AssetManagerHelper.getDiscDir(ctx)
        if (!outDir.exists() && !outDir.mkdirs()) {
            throw IOException("Could not create ${outDir.absolutePath}")
        }

        // Copy bundled Battle Play .rte routes first so they are present before .import_ok
        if (listener?.onProgress("Preparing Battle Play routes", 0, 1000, "vs/*.rte") == true)
            throw IOException("Import canceled")
        AssetManagerHelper.copyBundledVsRoutes(ctx)

        val pfd = ctx.contentResolver.openFileDescriptor(romUri, "r")
            ?: throw IOException("Could not open selected .nds file")

        var tempCopy: File? = null
        try {
            val size = pfd.statSize
            val rc: Int = if (size > 0L) {
                pfd.use { descriptor ->
                    nativeImportNdsFd(descriptor.fd, size, outDir.absolutePath, verifySha1, listener)
                }
            } else {
                // Non-seekable cloud document provider fallback: stage temporarily in cacheDir
                pfd.close()
                val tmp = File(ctx.cacheDir, "srdc_import_rom.tmp")
                tempCopy = tmp
                val buf = ByteArray(128 * 1024)
                ctx.contentResolver.openInputStream(romUri)?.use { input ->
                    FileOutputStream(tmp).use { output ->
                        while (true) {
                            val r = input.read(buf)
                            if (r <= 0) break
                            output.write(buf, 0, r)
                            if (listener?.onProgress("Reading ROM", 0, 0, "Copying file...") == true)
                                throw IOException("Import canceled")
                        }
                    }
                } ?: throw IOException("Could not read selected .nds stream")

                ParcelFileDescriptor.open(tmp, ParcelFileDescriptor.MODE_READ_ONLY).use { localPfd ->
                    nativeImportNdsFd(localPfd.fd, tmp.length(), outDir.absolutePath, verifySha1, listener)
                }
            }

            return if (rc == 0) {
                ImportResult(0, "Import complete! Launching Sonic Rush...")
            } else {
                ImportResult(rc, nativeErrorMessage(rc))
            }
        } finally {
            tempCopy?.delete()
        }
    }
}
