package com.sonicrush.port

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import java.io.File
import java.io.FileOutputStream
import java.io.IOException

/**
 * Manages game asset directory layout, bundled Battle Play routes (.rte),
 * completion marker (.import_ok), and fallback SAF folder import.
 * Assets are stored in app-private external storage (<externalFilesDir>/disc) and
 * save data in internal storage (<filesDir>/sonicrush.sav).
 */
object AssetManagerHelper {

    const val IMPORT_MARKER_NAME = ".import_ok"

    fun interface ProgressCallback {
        fun onProgress(filesCopied: Int, bytesCopied: Long, currentName: String)
    }

    private val KNOWN_TOP_ENTRIES = setOf(
        "data.pak", "stages", "objects", "music", "sound", "vs",
        "player", "menus", "ui", "boss", "cutscene", "special",
        "zonefx", "demo", "models", "sprites"
    )

    fun getDiscDir(ctx: Context): File {
        val ext = ctx.getExternalFilesDir(null)
        return File(ext ?: ctx.filesDir, "disc")
    }

    fun getSaveFile(ctx: Context): File = File(ctx.filesDir, "sonicrush.sav")

    fun getImportMarker(ctx: Context): File = File(getDiscDir(ctx), IMPORT_MARKER_NAME)

    fun hasImportMarker(ctx: Context): Boolean {
        val marker = getImportMarker(ctx)
        return marker.isFile && marker.length() > 0
    }

    fun hasRequiredAssets(ctx: Context): Boolean {
        val disc = getDiscDir(ctx)
        if (!disc.isDirectory) return false
        val phys = File(disc, "player/physics.bin")
        val pak = File(disc, "data.pak")
        val streams = File(disc, "music/streams.txt")
        if (hasImportMarker(ctx)) {
            return phys.isFile && pak.isFile && streams.isFile
        }
        // Also accept manually imported disc folders (fallback SAF folder import)
        return phys.isFile && pak.isFile && streams.isFile
    }

    /**
     * Copies the 28 bundled Battle Play route files (assets/vs/z*_*.rte, which contain
     * recorded controller inputs and zero ROM data) into <disc>/vs/.
     */
    @Throws(IOException::class)
    fun copyBundledVsRoutes(ctx: Context): Int {
        val vsDir = File(getDiscDir(ctx), "vs")
        if (!vsDir.exists() && !vsDir.mkdirs()) {
            throw IOException("Could not create ${vsDir.absolutePath}")
        }
        val names = ctx.assets.list("vs")?.filter { it.endsWith(".rte") } ?: return 0
        val buf = ByteArray(64 * 1024)
        var copied = 0
        for (name in names) {
            val outFile = File(vsDir, name)
            ctx.assets.open("vs/$name").use { input ->
                FileOutputStream(outFile).use { output ->
                    while (true) {
                        val r = input.read(buf)
                        if (r <= 0) break
                        output.write(buf, 0, r)
                    }
                }
            }
            copied++
        }
        return copied
    }

    fun describeStatus(ctx: Context): String {
        val disc = getDiscDir(ctx)
        val hasMarker = hasImportMarker(ctx)
        val hasPak = File(disc, "data.pak").isFile
        val hasPhys = File(disc, "player/physics.bin").isFile
        val hasMusic = File(disc, "music/streams.txt").isFile
        val hasStages = File(disc, "stages").isDirectory
        val rteCount = File(disc, "vs").listFiles { f -> f.name.endsWith(".rte") }?.size ?: 0
        return buildString {
            append("Storage:\n").append(disc.absolutePath).append("\n\n")
            append("Import marker: ").append(if (hasMarker) "OK" else "not imported").append('\n')
            append("data.pak: ").append(if (hasPak) "OK" else "missing").append('\n')
            append("player/physics.bin: ").append(if (hasPhys) "OK" else "missing").append('\n')
            append("music/streams.txt: ").append(if (hasMusic) "OK" else "missing").append('\n')
            append("stages/: ").append(if (hasStages) "OK" else "missing").append('\n')
            append("vs routes: ").append(rteCount).append("/28")
        }
    }

    @Throws(IOException::class)
    fun importFromTreeUri(ctx: Context, treeUri: Uri, cb: ProgressCallback?): Int {
        val root = DocumentFile.fromTreeUri(ctx, treeUri)
        if (root == null || !root.isDirectory) {
            throw IOException("Selected folder is not accessible")
        }

        // Support selecting either build/disc directly or its parent directory containing disc/
        val maybeDisc = root.findFile("disc")
        val srcRoot = if (
            root.findFile("data.pak") == null &&
            root.findFile("player") == null &&
            maybeDisc != null && maybeDisc.isDirectory
        ) maybeDisc else root

        val dstRoot = getDiscDir(ctx)
        if (!dstRoot.exists() && !dstRoot.mkdirs()) {
            throw IOException("Could not create ${dstRoot.absolutePath}")
        }

        val state = CopyState()
        val buf = ByteArray(64 * 1024)
        copyDirRecursive(ctx, srcRoot, dstRoot, isTopLevel = true, buf = buf, state = state, cb = cb)
        return state.files
    }

    private class CopyState {
        var files: Int = 0
        var bytes: Long = 0L
    }

    @Throws(IOException::class)
    private fun copyDirRecursive(
        ctx: Context,
        srcDir: DocumentFile,
        dstDir: File,
        isTopLevel: Boolean,
        buf: ByteArray,
        state: CopyState,
        cb: ProgressCallback?
    ) {
        if (!dstDir.exists() && !dstDir.mkdirs()) {
            throw IOException("Could not create directory ${dstDir.absolutePath}")
        }
        for (child in srcDir.listFiles()) {
            val name = child.name ?: continue
            if (name.startsWith(".")) continue
            if (name.isEmpty() || '/' in name || '\\' in name || '\u0000' in name) {
                throw IOException("Invalid file name in the game folder")
            }
            if (isTopLevel && name !in KNOWN_TOP_ENTRIES && !name.endsWith(".pak")) continue

            if (child.isDirectory) {
                copyDirRecursive(ctx, child, File(dstDir, name), isTopLevel = false, buf = buf, state = state, cb = cb)
            } else if (child.isFile) {
                val outFile = File(dstDir, name)
                val stream = ctx.contentResolver.openInputStream(child.uri)
                    ?: throw IOException("Could not read $name")
                stream.use { input ->
                    FileOutputStream(outFile).use { output ->
                        while (true) {
                            val r = input.read(buf)
                            if (r <= 0) break
                            output.write(buf, 0, r)
                            state.bytes += r
                        }
                    }
                }
                state.files++
                cb?.onProgress(state.files, state.bytes, name)
            }
        }
    }
}
