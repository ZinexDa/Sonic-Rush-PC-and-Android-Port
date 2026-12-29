package com.sonicrush.port

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.TextView
import kotlin.math.min
import kotlin.math.roundToInt

/** Full-screen draft. Done returns to Options, where Save commits all settings. */
@SuppressLint("ClickableViewAccessibility")
internal class TouchEditor(
    context: Context,
    private val art: RushArt,
    layout: TouchLayout,
    private val fill: Boolean,
    done: (TouchLayout) -> Unit
) : FrameLayout(context) {
    private val preview = TouchOverlayView(context, layout)
    private val panel = LinearLayout(context)
    private val edit = RushButton(context, art, "EDIT", true) { showPanel() }
    private val sizeText = caption()
    private val opacityText = caption()
    private val hint = caption().apply { text = "Drag buttons to move. Tap empty space to hide this panel." }
    private var key = Control.PAD
    private var testing = false
    private var beforeMove: TouchLayout? = null
    private val actions = LinearLayout(context)
    private val size = slider(Placement.MAX_SIZE - Placement.MIN_SIZE) { value ->
        preview.controls = preview.controls.resize(key, value + Placement.MIN_SIZE)
        updateLabels()
    }
    private val opacity = slider(90) { value ->
        preview.controls = preview.controls.copy(opacity = value + 10)
        updateLabels()
    }
    private val grid = Paint()
    private val slop = ViewConfiguration.get(context).scaledTouchSlop
    private var grabbed: ControlBounds? = null
    private var startX = 0f
    private var startY = 0f
    private var dragging = false
    private var pointer = -1

    init {
        setWillNotDraw(false)
        isMotionEventSplittingEnabled = false
        addView(preview, LayoutParams(-1, -1))
        preview.setOnTouchListener { _, event -> !testing && drag(event) }

        panel.orientation = LinearLayout.VERTICAL
        panel.isClickable = true
        panel.background = GradientDrawable().apply {
            setColor(0xf5f5ffff.toInt())
            setStroke((resources.displayMetrics.density * 2).roundToInt(), INK)
            cornerRadius = resources.displayMetrics.density * 8
        }
        addView(panel, LayoutParams(0, 0, Gravity.CENTER))
        fun row(view: View, weight: Float) = panel.addView(view, LinearLayout.LayoutParams(-1, 0, weight))
        row(RushTitle(context, art, "EDIT CONTROLS"), 17f)
        row(hint, 12f)
        row(sizeText, 9f)
        row(size, 16f)
        row(opacityText, 9f)
        row(opacity, 16f)
        fun action(caption: String, primary: Boolean = false, click: () -> Unit) {
            actions.addView(RushButton(context, art, caption, primary, click = click),
                LinearLayout.LayoutParams(0, -1, 1f))
        }
        action("RESET") {
            preview.controls = TouchLayout()
            key = Control.PAD
            showPanel()
        }
        action("TEST") {
            testing = true
            panel.visibility = INVISIBLE
            preview.selected = null
            edit.visibility = VISIBLE
            if (!isInTouchMode) edit.requestFocus()
            invalidate()
        }
        action("DONE", true) { done(preview.controls) }
        row(actions, 21f)
        addView(edit, LayoutParams(0, 0, Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL))
        showPanel()
    }

    private fun caption() = TextView(context).apply {
        setTextColor(INK)
        typeface = Typeface.DEFAULT_BOLD
        gravity = Gravity.CENTER
        includeFontPadding = false
    }

    private fun slider(limit: Int, change: (Int) -> Unit) = RushSlider(context).apply {
        max = limit
        setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(bar: SeekBar, value: Int, fromUser: Boolean) {
                if (fromUser) change(value)
            }
            override fun onStartTrackingTouch(bar: SeekBar) {}
            override fun onStopTrackingTouch(bar: SeekBar) {}
        })
    }

    private fun updateLabels() {
        sizeText.text = "${key.label} SIZE   ${preview.controls[key].size}%"
        opacityText.text = "ALL BUTTONS   •   OPACITY   ${preview.controls.opacity}%"
        size.contentDescription = sizeText.text
        opacity.contentDescription = opacityText.text
    }

    private fun showPanel() {
        beforeMove = null
        preview.releaseTouches()
        testing = false
        panel.visibility = VISIBLE
        edit.visibility = GONE
        preview.selected = key
        size.progress = preview.controls[key].size - Placement.MIN_SIZE
        opacity.progress = preview.controls.opacity - 10
        updateLabels()
        if (!isInTouchMode && !panel.hasFocus()) size.requestFocus()
        invalidate()
    }

    fun navigate(action: PadAction) {
        if (pointer >= 0) return // Never move a control using two inputs at once.
        val dx = when (action) { PadAction.LEFT -> -1; PadAction.RIGHT -> 1; else -> 0 }
        val dy = when (action) { PadAction.UP -> -1; PadAction.DOWN -> 1; else -> 0 }
        if (beforeMove != null) {
            if (action == PadAction.CONFIRM || action == PadAction.MOVE) {
                showPanel()
                return
            }
            val geometry = preview.geometry ?: return
            val pos = geometry.buttons.getValue(key)
            val step = geometry.unit * .025f
            if (dx != 0 || dy != 0) preview.controls =
                geometry.move(preview.controls, key, pos.x + step * dx, pos.y + step * dy)
            return
        }
        if (panel.visibility != VISIBLE) {
            if (action == PadAction.CONFIRM) showPanel()
            return
        }
        hint.text = "L/R  Select button     X  Move     Left/right  Adjust"
        val focused = panel.findFocus() ?: size
        focused.requestFocusFromTouch()
        when (action) {
            PadAction.MOVE -> {
                beforeMove = preview.controls
                panel.visibility = INVISIBLE
                invalidate()
            }
            PadAction.PREVIOUS, PadAction.NEXT -> {
                val count = Control.entries.size
                val delta = if (action == PadAction.NEXT) 1 else -1
                key = Control.entries[(key.ordinal + delta + count) % count]
                showPanel()
                size.requestFocusFromTouch()
            }
            PadAction.CONFIRM -> when (focused) {
                size -> opacity.requestFocusFromTouch()
                opacity -> actions.getChildAt(2).requestFocusFromTouch()
                else -> focused.performClick()
            }
            PadAction.UP, PadAction.DOWN -> {
                val next = when (focused) {
                    size -> if (dy > 0) opacity else size
                    opacity -> if (dy > 0) actions.getChildAt(2) else size
                    else -> if (dy < 0) opacity else focused
                }
                next.requestFocusFromTouch()
            }
            PadAction.LEFT, PadAction.RIGHT -> when (focused) {
                size -> {
                    preview.controls = preview.controls.resize(key, preview.controls[key].size + 5 * dx)
                    showPanel()
                }
                opacity -> {
                    val value = (preview.controls.opacity + 5 * dx).coerceIn(10, 100)
                    preview.controls = preview.controls.copy(opacity = value)
                    showPanel()
                }
                else -> actions.getChildAt((actions.indexOfChild(focused) + dx).coerceIn(0, 2))
                    .requestFocusFromTouch()
            }
            PadAction.BACK -> Unit // Handled by SetupActivity.
        }
    }

    // Back exits the test or restores the toolbar before abandoning a draft.
    fun back(): Boolean {
        if (panel.visibility == VISIBLE) return false
        beforeMove?.let { preview.controls = it }
        showPanel()
        return true
    }

    private fun drag(event: MotionEvent): Boolean {
        val geometry = preview.geometry ?: return false
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                if (beforeMove != null) {
                    showPanel()
                    return true
                }
                hint.text = "Drag buttons to move. Tap empty space to hide this panel."
                startX = event.x
                startY = event.y
                pointer = event.getPointerId(0)
                dragging = false
                grabbed = geometry.hit(startX, startY)?.let { geometry.buttons[it] }
                grabbed?.let {
                    key = it.key
                    preview.selected = key
                    panel.visibility = INVISIBLE
                    invalidate()
                }
            }
            MotionEvent.ACTION_MOVE -> {
                val i = event.findPointerIndex(pointer)
                if (i < 0) return true
                val dx = event.getX(i) - startX
                val dy = event.getY(i) - startY
                if (dx * dx + dy * dy > slop * slop) dragging = true
                val b = grabbed
                if (b != null && dragging) {
                    preview.controls = geometry.move(preview.controls, b.key, b.x + dx, b.y + dy)
                }
            }
            MotionEvent.ACTION_CANCEL, MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                if (event.actionMasked == MotionEvent.ACTION_POINTER_UP &&
                    event.getPointerId(event.actionIndex) != pointer) return true
                if (pointer < 0) return true
                if (grabbed == null && !dragging && panel.visibility == VISIBLE &&
                    event.actionMasked != MotionEvent.ACTION_CANCEL) {
                    panel.visibility = INVISIBLE
                } else showPanel()
                pointer = -1
                grabbed = null
                invalidate()
            }
        }
        return true
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val w = MeasureSpec.getSize(widthMeasureSpec)
        val h = MeasureSpec.getSize(heightMeasureSpec)
        val unit = min(w / 1.6f, h.toFloat())
        panel.layoutParams.width = (unit * .85f).roundToInt()
        panel.layoutParams.height = (unit * .62f).roundToInt()
        val padding = (unit * .022f).roundToInt()
        panel.setPadding(padding, padding, padding, padding)
        hint.setTextSize(TypedValue.COMPLEX_UNIT_PX, unit * .029f)
        for (label in listOf(sizeText, opacityText)) label.setTextSize(TypedValue.COMPLEX_UNIT_PX, unit * .039f)
        edit.layoutParams.width = (unit * .37f).roundToInt()
        edit.layoutParams.height = (unit * .15f).roundToInt()
        super.onMeasure(widthMeasureSpec, heightMeasureSpec)
    }

    // Show the actual game viewport so controls can be moved into the side bars.
    override fun onDraw(canvas: Canvas) {
        canvas.drawColor(Color.BLACK)
        val side = if (fill) 0f else maxOf(0f, (width - height * 4f / 3) / 2)
        canvas.save()
        canvas.clipRect(side, 0f, width - side, height.toFloat())
        canvas.drawColor(0xff063285.toInt())
        val cell = (height / 18f).coerceAtLeast(1f)
        grid.color = 0xff114498.toInt()
        var x = side
        while (x < width - side) {
            canvas.drawLine(x, 0f, x, height.toFloat(), grid)
            x += cell
        }
        for (i in 1..17) canvas.drawLine(side, i * cell, width - side, i * cell, grid)
        if (!testing && panel.visibility != VISIBLE && grabbed == null) {
            val label = if (beforeMove != null) "MOVE ${key.label}   A APPLY   B CANCEL" else "TAP TO SHOW PANEL"
            art.label(canvas, label, width / 2f, height * .93f,
                width * .54f, height * .026f, Color.WHITE)
        }
        canvas.restore()
    }
}

/** Keep native SeekBar input and focus, with a segmented meter and gold handle. */
@SuppressLint("AppCompatCustomView")
internal class RushSlider(context: Context) : SeekBar(context) {
    private val paint = Paint()

    init {
        layoutDirection = LAYOUT_DIRECTION_LTR
        background = null
        thumb = null
        thumbOffset = 0
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        val edge = (h * .32f).roundToInt()
        setPadding(edge, 0, edge, 0)
        super.onSizeChanged(w, h, oldw, oldh)
    }

    override fun drawableStateChanged() {
        super.drawableStateChanged()
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val h = height.toFloat()
        val left = paddingLeft.toFloat()
        val span = width - paddingRight - left
        val fraction = progress.toFloat() / max
        val x = left + span * fraction
        paint.color = INK
        canvas.drawRect(left, h * .3f, left + span, h * .7f, paint)
        for (i in 0 until 25) {
            paint.color = if (i < fraction * 25) BLUE else 0xffb5e8ff.toInt()
            canvas.drawRect(left + span * (i + .09f) / 25, h * .35f,
                left + span * (i + .91f) / 25, h * .65f, paint)
        }
        paint.color = INK
        canvas.drawRect(x - h * .28f, h * .1f, x + h * .28f, h * .9f, paint)
        paint.color = if (isPressed || isFocused) Color.WHITE else GOLD
        canvas.drawRect(x - h * .21f, h * .17f, x + h * .21f, h * .83f, paint)
        paint.color = 0xffee9100.toInt()
        canvas.drawRect(x - h * .21f, h * .7f, x + h * .21f, h * .83f, paint)
    }
}
