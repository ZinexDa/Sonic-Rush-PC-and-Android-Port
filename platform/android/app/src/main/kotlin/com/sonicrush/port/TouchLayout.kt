package com.sonicrush.port

import kotlin.math.abs
import kotlin.math.min

// The bit positions match engine/input.h. The D-pad contributes up to two bits.
internal enum class Control(val label: String, val bit: Int, val width: Float, val height: Float) {
    PAD("D-PAD", 0, .38f, .38f),
    A("A", 1 shl 4, .156f, .156f),
    B("B", 1 shl 6, .156f, .156f),
    X("X", 1 shl 5, .156f, .156f),
    Y("Y", 1 shl 7, .156f, .156f),
    L("L", 1 shl 10, .18f, .095f),
    R("R", 1 shl 9, .18f, .095f),
    START("START", 1 shl 8, .21f, .085f);

    val round get() = this != PAD && width == height
}

// Unmoved buttons keep their edge anchors even on a different aspect ratio.
internal data class Placement(val x: Float? = null, val y: Float? = null, val size: Int = 100) {
    companion object {
        const val MIN_SIZE = 60
        const val MAX_SIZE = 160
    }
}

internal data class TouchLayout(
    val positions: Map<Control, Placement> = emptyMap(),
    val opacity: Int = 55,
    val portraitPositions: Map<Control, Placement> = emptyMap()
) {
    operator fun get(key: Control) = positions[key] ?: Placement()

    fun get(key: Control, portrait: Boolean) =
        (if (portrait) portraitPositions[key] else positions[key]) ?: Placement()

    fun resize(key: Control, percent: Int, portrait: Boolean = false): TouchLayout {
        val updated = get(key, portrait).copy(size = percent.coerceIn(Placement.MIN_SIZE, Placement.MAX_SIZE))
        return if (portrait) copy(portraitPositions = portraitPositions + (key to updated))
        else copy(positions = positions + (key to updated))
    }

    fun move(key: Control, centerX: Float, centerY: Float, portrait: Boolean = false): TouchLayout {
        val updated = get(key, portrait).copy(x = centerX.coerceIn(0f, 1f), y = centerY.coerceIn(0f, 1f))
        return if (portrait) copy(portraitPositions = portraitPositions + (key to updated))
        else copy(positions = positions + (key to updated))
    }

    fun reset(portrait: Boolean) =
        if (portrait) copy(portraitPositions = emptyMap()) else copy(positions = emptyMap())
}

internal data class ControlBounds(val key: Control, val x: Float, val y: Float, val rx: Float, val ry: Float)

/** One source of geometry for the editor, rendering and hit testing. */
internal class TouchGeometry(layout: TouchLayout, val width: Float, val height: Float) {
    val portrait = height > width
    val unit = min(width, height)
    private val edge = unit * .018f
    val buttons = Control.entries.associateWith { key ->
        val p = layout.get(key, portrait)
        val rx = unit * key.width * p.size / 200f
        val ry = unit * key.height * p.size / 200f
        val x = p.x?.times(width) ?: if (portrait) when (key) {
            Control.PAD -> .245f * unit
            Control.L -> .135f * unit
            Control.R -> width - .135f * unit
            Control.START -> width / 2
            Control.A -> width - .118f * unit
            Control.Y -> width - .354f * unit
            Control.B, Control.X -> width - .236f * unit
        } else when (key) {
            Control.PAD -> .2635f * unit
            Control.L -> .135f * unit
            Control.R -> width - .135f * unit
            Control.START -> width / 2
            Control.A -> width - .127f * unit
            Control.Y -> width - .369f * unit
            Control.B, Control.X -> width - .248f * unit
        }
        val y = p.y?.times(height) ?: if (portrait) when (key) {
            Control.L, Control.R, Control.START -> height - .555f * unit
            Control.PAD -> height - .265f * unit
            Control.X -> height - .380f * unit
            Control.B -> height - .150f * unit
            Control.A, Control.Y -> height - .265f * unit
        } else when (key) {
            Control.PAD -> height - .245f * unit
            Control.L, Control.R, Control.START -> .093f * unit
            Control.X -> height - .361f * unit
            Control.B -> height - .119f * unit
            Control.A, Control.Y -> height - .24f * unit
        }
        ControlBounds(key, x.coerceIn(rx + edge, width - rx - edge),
            y.coerceIn(ry + edge, height - ry - edge), rx, ry)
    }

    val pad = buttons.getValue(Control.PAD)

    // Choose the nearest button in overlapping touch margins. The whole square
    // enclosing the D-pad, including its neutral center, can start a gesture.
    fun hit(x: Float, y: Float): Control? {
        var nearest: Control? = null
        var best = Float.MAX_VALUE
        for (b in buttons.values) {
            val dx = abs(x - b.x) / b.rx
            val dy = abs(y - b.y) / b.ry
            val distance = if (b.key.round) dx * dx + dy * dy else maxOf(dx, dy) * maxOf(dx, dy)
            val reach = if (b.key == Control.PAD) 1.12f else 1.22f
            if (distance <= reach * reach && distance < best) {
                nearest = b.key
                best = distance
            }
        }
        return nearest
    }

    fun move(layout: TouchLayout, key: Control, x: Float, y: Float): TouchLayout {
        val b = buttons.getValue(key)
        return layout.move(key, x.coerceIn(b.rx + edge, width - b.rx - edge) / width,
            y.coerceIn(b.ry + edge, height - b.ry - edge) / height, portrait)
    }
}

/** Android can reorder pointer indices at any time. Only the pad owner's ID
 * follows the thumb past the edge, until release or cancellation. */
internal class TouchInput(val geometry: TouchGeometry) {
    private var owner = -1

    fun begin(id: Int, x: Float, y: Float): Boolean {
        val key = geometry.hit(x, y) ?: return false
        if (key == Control.PAD && owner < 0) owner = id
        return true
    }

    fun end(id: Int) {
        if (owner == id) clear()
    }

    fun clear() { owner = -1 }

    fun mask(id: Int, x: Float, y: Float): Int {
        if (id != owner) return geometry.hit(x, y)?.bit ?: 0
        val pad = geometry.pad
        val dx = x - pad.x
        val dy = y - pad.y
        val dead = pad.rx * .14f
        if (dx * dx + dy * dy < dead * dead) return 0
        var mask = 0
        if (abs(dx) >= abs(dy) * .5f) mask = if (dx < 0) LEFT else RIGHT
        if (abs(dy) >= abs(dx) * .5f) mask = mask or (if (dy < 0) UP else DOWN)
        return mask
    }

    companion object {
        const val LEFT = 1
        const val RIGHT = 2
        const val UP = 4
        const val DOWN = 8
    }
}
