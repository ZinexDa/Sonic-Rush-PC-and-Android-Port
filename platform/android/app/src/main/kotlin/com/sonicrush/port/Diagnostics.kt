package com.sonicrush.port

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.content.pm.ApplicationInfo
import android.net.Uri
import android.os.Build
import android.view.WindowManager
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.io.Writer
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/** Export only the game's own diagnostics. Never collect system logcat or save data. */
internal object Diagnostics {
    private const val MAX_SESSION_BYTES = 512 * 1024
    private const val LOG_HEADER = "Sonic Rush diagnostics v1\n"
    private val safeId = Regex("[a-z0-9][a-z0-9._-]{0,62}")
    private val safeVersion = Regex("[A-Za-z0-9._+ -]{1,63}")
    private val privateText = Regex("""(?i)://|[a-z]:[\\/]|/(?:storage|sdcard|data|mnt|home|users)/|@[a-z0-9.-]{1,128}\.[a-z]{2,}""")

    /** Called on the launcher's worker thread. Returns whether session data was available. */
    fun export(context: Context, destination: Uri): Boolean {
        val stream = context.contentResolver.openOutputStream(destination, "w")
            ?: throw IOException("Unable to open document")
        return stream.bufferedWriter(Charsets.UTF_8).use { out ->
            out.writeHeader(context)
            out.writeMods(context)
            val current = out.writeSession(context, "Latest session", "sonicrush.log")
            val previous = out.writeSession(context, "Previous session", "sonicrush.previous.log")
            current || previous
        }
    }

    @Suppress("DEPRECATION") // API 21 compatible package and display queries.
    private fun Writer.writeHeader(context: Context) {
        val app = context.packageManager.getPackageInfo(context.packageName, 0)
        val debug = context.applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE != 0
        val date = SimpleDateFormat("yyyy-MM-dd HH:mm:ss 'UTC'", Locale.US).apply {
            timeZone = TimeZone.getTimeZone("UTC")
        }
        appendLine("Sonic Rush Android diagnostics v1")
        appendLine("Exported ${date.format(Date())}")
        appendLine("Build ${app.versionName} (${app.versionCode}) debug=$debug")
        appendLine("Device ${Build.MANUFACTURER} ${Build.MODEL} / Android ${Build.VERSION.RELEASE} (API ${Build.VERSION.SDK_INT})")
        appendLine("Supported ABIs ${Build.SUPPORTED_ABIS.joinToString()}")
        val metrics = context.resources.displayMetrics
        val display = (context.getSystemService(Context.WINDOW_SERVICE) as WindowManager).defaultDisplay
        appendLine("Launcher ${metrics.widthPixels}x${metrics.heightPixels} / ${metrics.densityDpi} dpi / ${display.refreshRate} Hz")
        val mem = ActivityManager.MemoryInfo()
        val manager = context.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
        manager.getMemoryInfo(mem)
        appendLine("RAM at export total=${mem.totalMem / 1048576} MiB available=${mem.availMem / 1048576} MiB low=${mem.lowMemory}")
        if (Build.VERSION.SDK_INT >= 30) {
            val exit = try {
                manager.getHistoricalProcessExitReasons(context.packageName, 0, 0)
                    .firstOrNull { it.processName == "${context.packageName}:game" }
            } catch (_: RuntimeException) {
                null // Some ROMs restrict access to app exit history.
            }
            if (exit != null) {
                val reason = when (exit.reason) {
                    ApplicationExitInfo.REASON_ANR -> "not responding"
                    ApplicationExitInfo.REASON_CRASH -> "crash"
                    ApplicationExitInfo.REASON_CRASH_NATIVE -> "native crash"
                    ApplicationExitInfo.REASON_EXIT_SELF -> "self exit"
                    ApplicationExitInfo.REASON_LOW_MEMORY -> "low memory"
                    ApplicationExitInfo.REASON_SIGNALED -> "signal"
                    ApplicationExitInfo.REASON_INITIALIZATION_FAILURE -> "initialization failure"
                    ApplicationExitInfo.REASON_USER_REQUESTED -> "user requested"
                    else -> "other"
                }
                appendLine("Last recorded game exit ${date.format(Date(exit.timestamp))} reason=${exit.reason} ($reason)")
            }
        }

        val saved = AppSettings(context)
        val layout = saved.touchLayout()
        appendLine("\n[Saved settings at export]")
        appendLine("Game data ready=${AssetManagerHelper.hasRequiredAssets(context)}")
        val screen = saved.displaySettings
        appendLine("Fill screen=${screen.fill} active=${screen.useFill} touch=${saved.touchEnabled} opacity=${layout.opacity}%")
        appendLine("120 FPS=${screen.fps120} dual screen=${screen.dualLabel} gamepad=${saved.gamepad.csv}")
        appendLine(DisplayOption.entries.joinToString(" ") { "${it.key}=${screen.label(it)}" })
        appendLine("Music=${saved.audio.music}% SFX=${saved.audio.sfx}%")
        for ((key, p) in layout.positions) {
            appendLine("${key.label} x=${p.x ?: "default"} y=${p.y ?: "default"} size=${p.size}%")
        }
        appendLine("Play without mods=${saved.noMods}")
    }

    private fun Writer.writeMods(context: Context) {
        appendLine("\n[Installed mods at export, highest priority first]")
        val mods = try {
            ModManagerBridge.list(context)
        } catch (_: IOException) {
            appendLine("Mod catalog unavailable")
            return
        }
        appendLine("Installed=${mods.size} enabled=${mods.count { it.enabled }}")
        for (mod in mods.take(256)) {
            val state = when {
                mod.error.isNotEmpty() -> "ERROR"
                mod.enabled -> "ON"
                else -> "OFF"
            }
            val id = mod.id.takeIf { safeId.matches(it) } ?: "(invalid ID)"
            val version = mod.version.takeIf { safeVersion.matches(it) } ?: "-"
            appendLine("$state $id version=$version files=${mod.files} overridden=${mod.shadowed}")
        }
        if (mods.size > 256) appendLine("Only the first 256 entries are shown.")
    }

    private fun Writer.writeSession(context: Context, title: String, fileName: String): Boolean {
        appendLine("\n[$title]")
        val file = File(context.filesDir, fileName)
        val text = try {
            if (!file.isFile || file.canonicalFile != File(context.filesDir.canonicalFile, fileName)) {
                appendLine("No session recorded.")
                return false
            }
            RandomAccessFile(file, "r").use { source ->
                val length = source.length()
                val bytes = ByteArray(minOf(length, MAX_SESSION_BYTES.toLong()).toInt())
                source.readFully(bytes)
                val log = bytes.decodeToString()
                if (!log.startsWith(LOG_HEADER)) "" else
                    if (length > bytes.size) log + "\n[Size limit reached]" else log
            }
        } catch (_: IOException) {
            appendLine("Session unavailable.")
            return false
        }
        if (text.isEmpty()) {
            appendLine("No valid session recorded.")
            return false
        }
        for (line in text.lineSequence()) {
            appendLine(if (privateText.containsMatchIn(line)) "[Private line omitted]" else line)
        }
        return true
    }
}
