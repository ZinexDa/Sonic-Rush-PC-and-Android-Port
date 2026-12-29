package com.sonicrush.port

import android.content.Context
import android.hardware.input.InputManager
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View

/** Only installed on SetupActivity. Gameplay stays entirely on the SDL input path. */
internal class LauncherPad(private val root: View, private val send: (PadAction) -> Unit) :
    InputManager.InputDeviceListener {
    private val manager = root.context.getSystemService(Context.INPUT_SERVICE) as? InputManager
    private val direction = PadDirection()
    private var pressed: Pair<Int, Int>? = null

    // Analog controllers may send a single axis event and then stay silent until release.
    private val repeat = object : Runnable {
        override fun run() {
            val held = direction.held ?: return
            if (!root.hasWindowFocus()) return clear()
            send(held)
            root.postDelayed(this, 105)
        }
    }

    init { manager?.registerInputDeviceListener(this, null) }

    fun close() {
        manager?.unregisterInputDeviceListener(this)
        clear()
    }

    fun clear() {
        pressed = null
        direction.clear()
        root.removeCallbacks(repeat)
    }

    private fun changed() {
        root.removeCallbacks(repeat)
        val held = direction.held ?: return
        pressed = null
        send(held)
        root.postDelayed(repeat, 360)
    }

    fun motion(event: MotionEvent): Boolean {
        if (!event.isFromSource(InputDevice.SOURCE_CLASS_JOYSTICK)) return false
        if (event.actionMasked == MotionEvent.ACTION_CANCEL) clear()
        if (pressed == null && event.actionMasked == MotionEvent.ACTION_MOVE && direction.motion(
                event.deviceId, event.getAxisValue(MotionEvent.AXIS_X),
                event.getAxisValue(MotionEvent.AXIS_Y), event.getAxisValue(MotionEvent.AXIS_HAT_X),
                event.getAxisValue(MotionEvent.AXIS_HAT_Y)
            )) changed()
        // Prevent ViewRoot from generating a second set of D-pad keys for this motion.
        return true
    }

    fun key(event: KeyEvent): Boolean {
        val action = when (event.keyCode) {
            KeyEvent.KEYCODE_DPAD_LEFT -> PadAction.LEFT
            KeyEvent.KEYCODE_DPAD_RIGHT -> PadAction.RIGHT
            KeyEvent.KEYCODE_DPAD_UP -> PadAction.UP
            KeyEvent.KEYCODE_DPAD_DOWN -> PadAction.DOWN
            KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_1, KeyEvent.KEYCODE_BUTTON_START,
            KeyEvent.KEYCODE_BUTTON_10,
            KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER,
            KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_SPACE -> PadAction.CONFIRM
            KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_2, KeyEvent.KEYCODE_BUTTON_9,
            KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BUTTON_SELECT -> PadAction.BACK
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_5, KeyEvent.KEYCODE_PAGE_UP -> PadAction.PREVIOUS
            KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_6, KeyEvent.KEYCODE_PAGE_DOWN -> PadAction.NEXT
            KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_3 -> PadAction.MOVE
            else -> return false
        }
        val down = event.action == KeyEvent.ACTION_DOWN
        if ((!down && event.action != KeyEvent.ACTION_UP) || (down && event.repeatCount != 0)) return true
        when (action) {
            PadAction.LEFT, PadAction.RIGHT, PadAction.UP, PadAction.DOWN ->
                if (direction.key(event.deviceId, action, down)) changed()
            else -> {
                // Release to confirm, so holding A cannot also skip the next screen.
                val button = event.deviceId to event.keyCode
                if (down) {
                    clear()
                    pressed = button
                } else if (button == pressed) {
                    pressed = null
                    if (!event.isCanceled) send(action)
                }
            }
        }
        return true
    }

    override fun onInputDeviceAdded(deviceId: Int) = Unit
    override fun onInputDeviceChanged(deviceId: Int) = Unit
    override fun onInputDeviceRemoved(deviceId: Int) = clear()
}
