package com.sonicrush.port

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import java.io.File
import java.io.IOException
import java.util.UUID

/**
 * Launcher backend. Run the blocking operations on a worker thread outside gameplay.
 * Installations start disabled. Changes take effect the next time the game starts.
 */
object ModManagerBridge {
    data class ModInfo(
        val id: String, val name: String, val author: String, val version: String,
        val description: String, val folder: String, val error: String,
        val enabled: Boolean, val managed: Boolean, val files: Int, val shadowed: Int
    )

    fun getModsDir(ctx: Context) = File(ctx.getExternalFilesDir(null) ?: ctx.filesDir, "mods")

    private inline fun <T> withRoot(ctx: Context, operation: (ByteArray) -> T): T {
        try {
            System.loadLibrary("srdc_importer_jni")
            return operation(getModsDir(ctx).absolutePath.encodeToByteArray())
        } catch (e: UnsatisfiedLinkError) {
            throw IOException("Native mod backend unavailable", e)
        } catch (e: RuntimeException) {
            // SAF providers can throw SecurityException or return an invalid document.
            throw IOException("Could not access mod files", e)
        }
    }

    /** Enabled entries are listed highest priority first. Broken entries have a nonempty error. */
    @Synchronized
    @Throws(IOException::class)
    fun list(ctx: Context): List<ModInfo> = withRoot(ctx) { root ->
        val entries = ArrayList<ModInfo>()
        nativeList(root, entries)
        entries
    }

    /** Replace the complete enabled list. Pass an empty list to disable all mods. */
    @Synchronized
    @Throws(IOException::class)
    fun setEnabledOrder(ctx: Context, ids: List<String>) = withRoot(ctx) { root ->
        nativeSetOrder(root, Array(ids.size) { ids[it].encodeToByteArray() })
    }

    @Synchronized
    @Throws(IOException::class)
    fun remove(ctx: Context, id: String) = withRoot(ctx) { root ->
        nativeRemove(root, id.encodeToByteArray())
    }

    /** Accepts a SAF document, including a non-seekable cloud stream. Returns the installed ID. */
    @Synchronized
    @Throws(IOException::class)
    fun installZip(ctx: Context, uri: Uri): String = install(ctx, uri, false)

    /** Accepts a SAF tree. Returns the installed ID. */
    @Synchronized
    @Throws(IOException::class)
    fun installFolder(ctx: Context, treeUri: Uri): String = install(ctx, treeUri, true)

    private const val MAX_BYTES = 512L * 1024 * 1024
    private const val MAX_FILE = 128L * 1024 * 1024
    private const val MAX_ENTRIES = 8192

    private fun install(ctx: Context, uri: Uri, tree: Boolean): String = withRoot(ctx) { root ->
        val temp = File(ctx.cacheDir, "sr-mod-${UUID.randomUUID()}" + if (tree) "" else ".zip")
        val created = if (tree) temp.mkdir() else temp.createNewFile()
        if (!created) throw IOException("Cannot create temporary mod files")
        try {
            val staging = Staging(ctx, uri)
            if (tree) staging.copyTree(DocumentsContract.getTreeDocumentId(uri), temp)
            else staging.copyFile(uri, temp, MAX_BYTES)
            nativeInstall(root, temp.absolutePath.encodeToByteArray()).decodeToString()
        } finally {
            temp.deleteRecursively()
        }
    }

    private class Staging(ctx: Context, private val uri: Uri) {
        private val resolver = ctx.contentResolver
        private val buffer = ByteArray(64 * 1024)
        private var remaining = MAX_BYTES
        private var entries = 0

        fun copyFile(source: Uri, dest: File, limit: Long) {
            val stream = resolver.openInputStream(source) ?: throw IOException("Cannot open document")
            var size = 0L
            stream.use { input ->
                dest.outputStream().use { output ->
                    while (true) {
                        val n = input.read(buffer)
                        if (n < 0) break
                        if (n == 0) throw IOException("Document read stalled")
                        size += n
                        remaining -= n
                        if (size > limit || remaining < 0) throw IOException("Mod exceeds size limit")
                        output.write(buffer, 0, n)
                    }
                }
            }
        }

        private class Child(val id: String, val name: String, val isDirectory: Boolean)

        // Query directly so provider failures cannot silently turn into a partial installation.
        // Release the provider's cursor before opening streams or querying nested directories.
        private fun children(id: String, root: Boolean): List<Child> {
            val children = DocumentsContract.buildChildDocumentsUriUsingTree(uri, id)
            val cols = arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE)
            val result = resolver.query(children, cols, null, null, null)
                ?: throw IOException("Cannot list mod folder")
            val items = ArrayList<Child>()
            result.use { cursor ->
                val indices = cols.map { cursor.getColumnIndexOrThrow(it) }
                while (cursor.moveToNext()) {
                    val childId = cursor.getString(indices[0]) ?: throw IOException("Missing document ID")
                    val name = cursor.getString(indices[1]) ?: throw IOException("Missing document name")
                    val isDirectory = cursor.getString(indices[2]) == Document.MIME_TYPE_DIR
                    // Do not open or count another installation's marker in the SAF copy.
                    if (root && !isDirectory && name == ".sr-installed") continue
                    if (++entries > MAX_ENTRIES) throw IOException("Too many mod files")
                    if (name.isEmpty() || name == "." || name == ".." || '/' in name ||
                        '\\' in name || '\u0000' in name || name.length > 255
                    ) throw IOException("Invalid document name")
                    items.add(Child(childId, name, isDirectory))
                }
                if (cursor.extras.getBoolean(DocumentsContract.EXTRA_LOADING) ||
                    cursor.extras.getCharSequence(DocumentsContract.EXTRA_ERROR) != null
                ) throw IOException("Incomplete mod folder listing")
            }
            return items
        }

        fun copyTree(id: String, dest: File, depth: Int = 0, prefixBytes: Int = 0) {
            if (depth >= 32) throw IOException("Mod folder nesting too deep")
            for (child in children(id, root = depth == 0)) {
                val length = child.name.encodeToByteArray().size
                if (length > 255 || prefixBytes + length >= 512) throw IOException("Mod path too long")
                val target = File(dest, child.name)
                if (child.isDirectory) {
                    if (!target.mkdir()) throw IOException("Cannot create mod folder")
                    copyTree(child.id, target, depth + 1, prefixBytes + length + 1)
                } else {
                    if (!target.createNewFile()) throw IOException("Duplicate file in mod folder")
                    copyFile(DocumentsContract.buildDocumentUriUsingTree(uri, child.id), target, MAX_FILE)
                }
            }
        }
    }

    // JNI exchanges standard UTF-8, including characters outside the BMP.
    @JvmStatic private external fun nativeList(root: ByteArray, entries: MutableList<ModInfo>)
    @JvmStatic private external fun nativeInstall(root: ByteArray, source: ByteArray): ByteArray
    @JvmStatic private external fun nativeSetOrder(root: ByteArray, ids: Array<ByteArray>)
    @JvmStatic private external fun nativeRemove(root: ByteArray, id: ByteArray)

    @JvmStatic
    private fun append(
        entries: MutableList<ModInfo>, id: ByteArray, name: ByteArray, author: ByteArray,
        version: ByteArray, description: ByteArray, folder: ByteArray, error: ByteArray,
        enabled: Boolean, managed: Boolean, files: Int, shadowed: Int
    ) {
        entries.add(ModInfo(
            id.decodeToString(), name.decodeToString(), author.decodeToString(),
            version.decodeToString(), description.decodeToString(), folder.decodeToString(),
            error.decodeToString(), enabled, managed, files, shadowed
        ))
    }

    @JvmStatic
    private fun fail(message: ByteArray) {
        throw IOException(message.decodeToString())
    }
}
