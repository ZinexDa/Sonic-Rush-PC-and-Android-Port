package com.sonicrush.port

/** Physical SDL positions, then action indices. See RUSH_GAMEPAD in input_sdl.c. */
internal class GamepadBindings private constructor(private val bindings: List<Int>) {
    companion object {
        val buttons = listOf("A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Start")
        val actions = listOf("Jump / Confirm", "Trick / Cancel", "Boost", "Alt. boost",
            "Left trigger", "Air action", "Pause")
        val defaults = GamepadBindings(listOf(0, 1, 2, 3, 4, 5, 4, 5, 6))

        fun parse(csv: String): GamepadBindings {
            if (csv.length != buttons.size * 2 - 1) return defaults
            val values = csv.split(',').map { it.toIntOrNull() ?: return defaults }
            if (values.size != buttons.size || values.any { it !in actions.indices } ||
                !values.containsAll(actions.indices.toList())) return defaults
            return GamepadBindings(values)
        }
    }

    val csv get() = bindings.joinToString(",")
    operator fun get(button: Int) = bindings[button]

    // Keep every DS action reachable. An extra binding can simply be reassigned.
    fun swapWith(button: Int, action: Int): Int? {
        val old = bindings[button]
        return if (old == action || bindings.count { it == old } > 1) null
            else bindings.indexOf(action)
    }

    fun assign(button: Int, action: Int): GamepadBindings {
        require(action in actions.indices)
        val changed = bindings.toMutableList()
        swapWith(button, action)?.let { changed[it] = bindings[button] }
        changed[button] = action
        return GamepadBindings(changed)
    }
}
