package com.sonicrush.port

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.view.MotionEvent
import android.view.View
import kotlin.math.roundToInt

/** The editor uses this same overlay for dragging controls and trying them out. */
internal class TouchOverlayView(
    context: Context,
    layout: TouchLayout,
    private val onMaskChanged: (Int) -> Unit = {}
) : View(context) {
    var controlsVisible = true
        set(value) {
            if (field == value) return
            field = value
            if (!value) releaseTouches()
            invalidate()
        }

    var selected: Control? = null
        set(value) {
            field = value
            invalidate()
        }

    var controls = layout
        set(value) {
            field = value
            updateGeometry()
        }
    private var input: TouchInput? = null
    val geometry get() = input?.geometry
    private var tracking = false
    private var currentMask = 0
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { strokeJoin = Paint.Join.ROUND }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.DEFAULT_BOLD
        textAlign = Paint.Align.CENTER
    }
    private val rect = RectF()
    private val cross = Path().apply {
        moveTo(-29f, -100f)
        lineTo(29f, -100f)
        lineTo(37f, -92f)
        lineTo(37f, -37f)
        lineTo(92f, -37f)
        lineTo(100f, -29f)
        lineTo(100f, 29f)
        lineTo(92f, 37f)
        lineTo(37f, 37f)
        lineTo(37f, 92f)
        lineTo(29f, 100f)
        lineTo(-29f, 100f)
        lineTo(-37f, 92f)
        lineTo(-37f, 37f)
        lineTo(-92f, 37f)
        lineTo(-100f, 29f)
        lineTo(-100f, -29f)
        lineTo(-92f, -37f)
        lineTo(-37f, -37f)
        lineTo(-37f, -92f)
        close()
    }
    private val arrow = Path().apply {
        moveTo(0f, -85f)
        lineTo(19f, -61f)
        lineTo(-19f, -61f)
        close()
    }
    private val directions = intArrayOf(TouchInput.UP, TouchInput.RIGHT, TouchInput.DOWN, TouchInput.LEFT)

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) = updateGeometry()

    private fun updateGeometry() {
        releaseTouches()
        input = if (width > 0 && height > 0)
            TouchInput(TouchGeometry(controls, width.toFloat(), height.toFloat())) else null
        invalidate()
    }

    private fun publish(mask: Int) {
        if (mask == currentMask) return
        currentMask = mask
        onMaskChanged(mask)
        invalidate()
    }

    fun releaseTouches() {
        tracking = false
        input?.clear()
        publish(0)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (!controlsVisible) return false
        val pad = input ?: return false
        val i = event.actionIndex
        when (event.actionMasked) {
            MotionEvent.ACTION_CANCEL, MotionEvent.ACTION_UP -> {
                releaseTouches()
                return true
            }
            MotionEvent.ACTION_DOWN -> {
                releaseTouches()
                tracking = pad.begin(event.getPointerId(i), event.getX(i), event.getY(i))
            }
            MotionEvent.ACTION_POINTER_DOWN -> if (tracking) {
                pad.begin(event.getPointerId(i), event.getX(i), event.getY(i))
            }
            MotionEvent.ACTION_POINTER_UP -> pad.end(event.getPointerId(i))
        }
        if (!tracking) return false
        var mask = 0
        for (j in 0 until event.pointerCount) {
            if (j == i && event.actionMasked == MotionEvent.ACTION_POINTER_UP) continue
            mask = mask or pad.mask(event.getPointerId(j), event.getX(j), event.getY(j))
        }
        publish(mask)
        // A neutral center still owns ACTION_DOWN and all following MOVE events.
        return true
    }

    override fun onDraw(canvas: Canvas) {
        if (!controlsVisible) return
        val g = geometry ?: return
        val alpha = (controls.opacity * 255f / 100).roundToInt()
        for (b in g.buttons.values) {
            if (b.key == Control.PAD) drawPad(canvas, b, alpha)
            else drawButton(canvas, b, alpha, g.unit)
        }
        selected?.let { key ->
            val b = g.buttons.getValue(key)
            val gap = g.unit * .011f
            rect.set(b.x - b.rx - gap, b.y - b.ry - gap, b.x + b.rx + gap, b.y + b.ry + gap)
            val radius = if (key.round) rect.height() / 2 else g.unit * .026f
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = g.unit * .011f
            paint.color = INK
            canvas.drawRoundRect(rect, radius, radius, paint)
            paint.strokeWidth = g.unit * .006f
            paint.color = GOLD
            canvas.drawRoundRect(rect, radius, radius, paint)
        }
    }

    private fun drawPad(canvas: Canvas, b: ControlBounds, alpha: Int) {
        canvas.save()
        canvas.translate(b.x, b.y)
        canvas.scale(b.rx / 100f, b.ry / 100f)
        paint.style = Paint.Style.FILL
        paint.color = 0xff172b50.toInt()
        paint.alpha = alpha
        canvas.drawPath(cross, paint)
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = 6f
        paint.color = 0xff04132c.toInt()
        paint.alpha = alpha
        canvas.drawPath(cross, paint)
        paint.strokeWidth = 3f
        paint.color = 0xffd1eaff.toInt()
        paint.alpha = alpha
        canvas.drawPath(cross, paint)
        paint.strokeWidth = 2f
        canvas.drawCircle(0f, 0f, 16f, paint)
        paint.style = Paint.Style.FILL
        for (bit in directions) {
            val active = currentMask and bit != 0
            if (active) {
                paint.color = GOLD
                paint.alpha = alpha
                rect.set(-31f, -94f, 31f, -32f)
                canvas.drawRoundRect(rect, 6f, 6f, paint)
            }
            paint.color = if (active) INK else Color.WHITE
            paint.alpha = alpha
            canvas.drawPath(arrow, paint)
            canvas.rotate(90f)
        }
        canvas.restore()
    }

    private fun drawButton(canvas: Canvas, b: ControlBounds, alpha: Int, unit: Float) {
        val active = currentMask and b.key.bit != 0
        val color = when (b.key) {
            Control.A -> 0xffdc304c.toInt()
            Control.B -> 0xff1486ec.toInt()
            Control.X -> 0xffdc8d00.toInt()
            Control.Y -> 0xff198d50.toInt()
            else -> 0xff263e61.toInt()
        }
        val radius = if (b.key.round) b.ry else b.ry * .72f
        rect.set(b.x - b.rx, b.y - b.ry, b.x + b.rx, b.y + b.ry)
        paint.style = Paint.Style.FILL
        paint.color = if (active) GOLD else color
        paint.alpha = if (active) alpha else alpha * 4 / 5
        canvas.drawRoundRect(rect, radius, radius, paint)
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = unit * .0045f
        paint.color = Color.WHITE
        paint.alpha = alpha
        canvas.drawRoundRect(rect, radius, radius, paint)
        text.textSize = b.ry * if (b.key.round) .82f else 1.05f
        text.color = if (active) INK else Color.WHITE
        text.alpha = alpha
        canvas.drawText(b.key.label, b.x, b.y - (text.descent() + text.ascent()) / 2, text)
    }
}
