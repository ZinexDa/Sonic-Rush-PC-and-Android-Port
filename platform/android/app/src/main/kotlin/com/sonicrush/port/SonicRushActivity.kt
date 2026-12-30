package com.sonicrush.port

import android.content.pm.ApplicationInfo
import android.content.res.Configuration
import android.os.Build
import android.os.Bundle
import android.view.InputDevice
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.RelativeLayout
import android.widget.Toast
import org.libsdl.app.SDLActivity
import java.io.Closeable
import java.io.File
import java.io.IOException

/**
 * Main SDL2 Activity for Sonic Rush Android port (Kotlin subclass of upstream SDLActivity).
 * Loads libSDL2.so + libsonicrush.so, passes --data / --save paths, manages immersive fullscreen,
 * hardware gamepad auto-detection, and TouchOverlayView.
 */
class SonicRushActivity : SDLActivity() {

    private var overlay: TouchOverlayView? = null
    private var saveLock: Closeable? = null
    private var userTouchEnabled = true
    private var wantsFastDisplay = false

    // Android's device list can contain TV remotes or sensors which aren't usable
    // controllers. SDL may also process a USB/Bluetooth removal after the system
    // callback or open HID devices without a Java event. Read its atomic count.
    private val syncOverlay = object : Runnable {
        override fun run() {
            val view = overlay ?: return
            val visible = userTouchEnabled && nativeHasGamepad() == 0
            view.controlsVisible = visible
            runCatching { nativeSetTouchVisible(if (visible) 1 else 0) }
            if (userTouchEnabled) view.postDelayed(this, 400)
        }
    }

    override fun getLibraries(): Array<String> = arrayOf("SDL2", "sonicrush")

    override fun getMainSharedObject(): String =
        "${applicationInfo.nativeLibraryDir}/libsonicrush.so"

    override fun getArguments(): Array<String> {
        // Only a local debuggable build can consume an app-private test request.
        // Never accept benchmark paths or command-line arguments from an intent.
        if (applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE != 0) {
            benchmarkArguments()?.let { return it }
        }
        val args = arrayOf(
            "--data", AssetManagerHelper.getDiscDir(this).absolutePath,
            "--save", AssetManagerHelper.getSaveFile(this).absolutePath
        )
        return if (intent.getBooleanExtra(EXTRA_NO_MODS, false)) args + "--no-mods"
        else args + arrayOf("--mods", ModManagerBridge.getModsDir(this).absolutePath)
    }

    private fun benchmarkArguments(): Array<String>? {
        val dir = File(cacheDir, "benchmark")
        val request = File(dir, "request")
        if (!request.isFile || request.length() !in 1L..128L) return null
        val fields = runCatching { request.readText().trim().split(" ") }.getOrNull() ?: return null
        val frames = fields.firstOrNull()?.toIntOrNull()?.takeIf { it in 1..120000 } ?: return null
        if (!request.delete()) return null
        val args = mutableListOf("--data", AssetManagerHelper.getDiscDir(this).absolutePath,
            "--save", File(dir, "test.sav").absolutePath, "--max-frames", frames.toString())
        if ("mods" in fields) args += listOf("--mods", File(dir, "mods").absolutePath)
        else args += "--no-mods"
        if ("capture" in fields) args += listOf("--screenshot", File(dir, "frame.bmp").absolutePath)
        return args.toTypedArray()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (mBrokenLibraries) return

        // SDL starts the game thread after onCreate. Keep launcher operations
        // from replacing its save until SDL has joined the thread in onDestroy.
        try {
            saveLock = SaveStore(AssetManagerHelper.getSaveFile(this)).acquire()
        } catch (e: IOException) {
            Toast.makeText(this, "Save data is unavailable. Try again later.", Toast.LENGTH_LONG).show()
            finish()
            return
        }

        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        applyImmersiveMode()

        val settings = AppSettings(this)
        userTouchEnabled = settings.touchEnabled
        // Only the game process inherits these settings, before SDL starts its main thread.
        val audio = settings.audio
        SDLActivity.nativeSetenv("RUSH_MUSIC_VOLUME", audio.music.toString())
        SDLActivity.nativeSetenv("RUSH_SFX_VOLUME", audio.sfx.toString())
        SDLActivity.nativeSetenv("RUSH_GAMEPAD", settings.gamepad.csv)
        val display = settings.displaySettings
        for ((key, value) in display.nativeOptions()) SDLActivity.nativeSetenv(key, value)
        runCatching { nativeSetFillScreen(if (display.useFill) 1 else 0) }
        runCatching { nativeSetTouchVisible(if (userTouchEnabled) 1 else 0) }
        wantsFastDisplay = display.fps120
        if (wantsFastDisplay) requestFastDisplay()

        val touchView = TouchOverlayView(this, settings.touchLayout()) { mask ->
            runCatching { nativeSetTouchMask(mask) }
        }
        overlay = touchView

        mLayout?.addView(
            touchView,
            RelativeLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        )

        touchView.controlsVisible = userTouchEnabled
    }

    // A preference for this SDL window only. Never change the system refresh
    // rate or switch resolution. The OS may override it, e.g. on battery saver.
    @Suppress("DEPRECATION")
    private fun requestFastDisplay() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.M) return
        val screen = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) display ?: return
            else windowManager.defaultDisplay
        val current = screen.mode
        val target = screen.supportedModes.filter {
            it.physicalWidth == current.physicalWidth && it.physicalHeight == current.physicalHeight
        }.minByOrNull { kotlin.math.abs(it.refreshRate - 120f) } ?: return
        if (target.refreshRate <= 60.5f) return
        window.attributes = window.attributes.apply { preferredDisplayModeId = target.modeId }
    }

    override fun onResume() {
        super.onResume()
        overlay?.removeCallbacks(syncOverlay)
        syncOverlay.run()
    }

    override fun onDestroy() {
        overlay?.removeCallbacks(syncOverlay)
        try {
            super.onDestroy()
        } finally {
            saveLock?.close()
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        applyImmersiveMode()
        if (wantsFastDisplay) requestFastDisplay()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) applyImmersiveMode() else overlay?.releaseTouches()
    }

    // Some Android pads report Select as BACK. Leave that event to SDL while
    // the phone's system Back and a TV remote's Back still return to the launcher.
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode != KeyEvent.KEYCODE_BACK) return super.dispatchKeyEvent(event)
        if (event.isFromSource(InputDevice.SOURCE_GAMEPAD) ||
            event.device?.supportsSource(InputDevice.SOURCE_GAMEPAD) == true ||
            event.device?.supportsSource(InputDevice.SOURCE_JOYSTICK) == true)
            return super.dispatchKeyEvent(event)
        if (event.action == KeyEvent.ACTION_UP && !event.isCanceled) finish()
        return true
    }

    override fun onPause() {
        overlay?.removeCallbacks(syncOverlay)
        overlay?.releaseTouches()
        super.onPause()
    }

    @Suppress("DEPRECATION")
    private fun applyImmersiveMode() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.insetsController?.let { controller ->
                controller.hide(WindowInsets.Type.statusBars() or WindowInsets.Type.navigationBars())
                controller.systemBarsBehavior =
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        } else {
            window.decorView.systemUiVisibility =
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                View.SYSTEM_UI_FLAG_FULLSCREEN or
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
        }
    }

    companion object {
        const val EXTRA_NO_MODS = "no_mods"

        @JvmStatic
        private external fun nativeSetTouchMask(mask: Int)

        @JvmStatic
        private external fun nativeSetFillScreen(fill: Int)

        @JvmStatic
        private external fun nativeSetTouchVisible(visible: Int)

        @JvmStatic
        private external fun nativeHasGamepad(): Int
    }
}
