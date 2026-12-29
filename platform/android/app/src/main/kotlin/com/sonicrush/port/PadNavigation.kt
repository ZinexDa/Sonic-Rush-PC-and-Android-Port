package com.sonicrush.port

import kotlin.math.abs

internal enum class PadAction {
    UP, DOWN, LEFT, RIGHT, CONFIRM, BACK, PREVIOUS, NEXT, MOVE
}

/** Treat a hat, a matching D-pad key and the left stick as one menu direction.
 * A second controller sending idle events must not cancel a held direction. */
internal class PadDirection {
    private var device = 0
    private var key: PadAction? = null
    private var axis: PadAction? = null
    val held get() = key ?: axis

    fun clear() {
        key = null
        axis = null
    }

    fun key(id: Int, action: PadAction, down: Boolean): Boolean {
        val previous = held
        if (down) {
            if (device != id) clear()
            device = id
            key = action
        } else if (device == id && action == key) {
            key = null
        }
        return previous != held
    }

    fun motion(id: Int, x: Float, y: Float, hatX: Float, hatY: Float): Boolean {
        val previous = held
        val hat = abs(hatX) >= .5f || abs(hatY) >= .5f
        val h = if (hat) hatX else x
        val v = if (hat) hatY else y
        val last = if (id == device) axis else null
        val distance = maxOf(abs(h), abs(v))
        val alignment = last?.let { component(it, h, v) } ?: 0f
        val direction = when {
            !h.isFinite() || !v.isFinite() -> null
            // Hysteresis both near center and when crossing the diagonal.
            alignment >= .35f && alignment + .12f >= distance -> last
            distance < .55f && !hat -> null
            abs(h) > abs(v) -> if (h > 0) PadAction.RIGHT else PadAction.LEFT
            else -> if (v > 0) PadAction.DOWN else PadAction.UP
        }
        if (id != device) {
            if (direction == null) return false
            clear()
            device = id
        }
        axis = direction
        return previous != held
    }

    private fun component(direction: PadAction, h: Float, v: Float) = when (direction) {
        PadAction.UP -> -v
        PadAction.DOWN -> v
        PadAction.LEFT -> -h
        else -> h
    }
}

/** Column 0 is the left panel, 1 is the main menu, 2 is a mod's switch.
 * Logical rows include off-screen mods so scrolling never traps focus. */
internal data class MenuSpot(val id: String, val column: Int, val row: Int) {
    fun next(items: Collection<MenuSpot>, action: PadAction): MenuSpot? {
        val vertical = action == PadAction.UP || action == PadAction.DOWN
        if (!vertical) {
            val to = column + if (action == PadAction.LEFT) -1 else 1
            return items.filter { it.column == to && (to != 2 || row == it.row) }
                .minByOrNull { abs(it.row - row) }
        }
        val step = if (action == PadAction.DOWN) 1 else -1
        // Error rows and the global switch do not have a second focus target.
        val target = items.filter {
            minOf(column, 1) == minOf(it.column, 1) && (it.row - row) * step > 0
        }.minByOrNull { abs(it.row - row) } ?: return null
        return items.find { it.row == target.row && it.column == column } ?: target
    }
}
