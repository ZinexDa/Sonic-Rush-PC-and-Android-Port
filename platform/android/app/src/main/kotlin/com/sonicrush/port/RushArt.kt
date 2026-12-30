package com.sonicrush.port

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.PorterDuffColorFilter
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Typeface
import android.os.SystemClock
import android.view.View
import android.widget.CompoundButton
import java.io.DataInputStream
import java.io.File
import kotlin.math.min

internal const val INK = 0xff071952.toInt()
internal const val BLUE = 0xff0871ff.toInt()
internal const val GOLD = 0xffffdb12.toInt()
private const val CYAN = 0xff00d7f5.toInt()

/** Converted menu background. The palette is BGR555 with index zero transparent. */
internal fun decodeMenuBackground(bytes: ByteArray): IntArray? {
    fun word(at: Int) = (bytes[at].toInt() and 255) or ((bytes[at + 1].toInt() and 255) shl 8)
    if (bytes.size != 528 + 256 * 192 || String(bytes, 0, 4, Charsets.US_ASCII) != "MNBG" ||
        word(4) != 256 || word(6) != 192) return null
    fun channel(v: Int) = ((v and 31) * 255 + 15) / 31
    val palette = IntArray(256)
    for (i in 1..255) {
        val c = word(16 + 2 * i)
        palette[i] = (255 shl 24) or (channel(c) shl 16) or
            (channel(c shr 5) shl 8) or channel(c shr 10)
    }
    return IntArray(256 * 192) { palette[bytes[528 + it].toInt() and 255] }
}

/** Original DS sprites are point-sampled. Keep the pixel grid visible on high-density displays. */
internal class RushArt(private val context: Context) {
    private val assets = context.assets
    private fun background(name: String) = runCatching {
        val source = File(AssetManagerHelper.getDiscDir(context), "menus/bg/$name.mnbg")
        val data = ByteArray(528 + 256 * 192)
        if (!source.isFile || source.length() != data.size.toLong()) return@runCatching null
        DataInputStream(source.inputStream()).use { it.readFully(data) }
        decodeMenuBackground(data)?.let { Bitmap.createBitmap(it, 256, 192, Bitmap.Config.ARGB_8888) }
    }.getOrNull() ?: sprite(name)
    private fun sprite(name: String, folder: String = "launcher") = runCatching {
        assets.open("$folder/$name.png").use { BitmapFactory.decodeStream(it) }
    }.getOrNull()
    private fun font(name: String) = runCatching {
        Typeface.createFromAsset(assets, "launcher/$name.ttf")
    }.getOrNull()

    private val menuFont = font("font8") ?: font("pixel") ?: Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
    val sonic = background("mnu_titl_bg01_a")
    val blaze = background("mnu_titl_bg03_a") ?: sonic
    private fun intro(name: String) = sprite(name, "intro")
    val stripes = background("mnu_titl_bg01_b") ?: intro("paper")
    val logo = background("title_logo_eng")
    val speed = if (sonic == null) intro("speed") else null
    val ring = if (sonic == null) intro("ring") else null
    val badge = if (sonic == null) intro("banner") ?: intro("star") else null
    val mark = if (sonic == null) intro("mark") else null

    // Fixed RGBA planes followed by the 96 printable RFNT tiles. The same
    // decoder also drives the Windows launcher (importer/launcher_art.h).
    private val data = RomImporterBridge.launcherArt(context)?.takeIf { it.size == 82624 }
    private var cursor = 0
    private fun plane(w: Int, h: Int): Bitmap? {
        val src = data ?: return null
        fun byte() = src[cursor++].toInt() and 255
        val rgba = IntArray(w * h) {
            val rgb = (byte() shl 16) or (byte() shl 8) or byte()
            (byte() shl 24) or rgb
        }
        return Bitmap.createBitmap(rgba, w, h, Bitmap.Config.ARGB_8888)
    }
    val back = plane(32, 32) ?: sprite("back")
    val focus = plane(140, 36) ?: sprite("focus") ?: intro("cursor")
    val menu = plane(144, 24) ?: sprite("menu")
    val plaque = plane(144, 24) ?: sprite("plaque") ?: intro("title")
    val button = plane(128, 24) ?: sprite("button") ?: intro("cool")
    val selected = plane(128, 24) ?: sprite("button_active") ?: intro("hot")
    private val glyphs = data?.let { src ->
        Array<Bitmap?>(96) { index ->
            val colors = IntArray(64) { if (src[cursor + index*64 + it].toInt() == 0) 0 else Color.WHITE }
            if (colors.any { it != 0 }) Bitmap.createBitmap(colors, 8, 8, Bitmap.Config.ARGB_8888) else null
        }
    }
    private val tint = Paint()
    private val letter = RectF()
    private val letters = Paint()
    private val bounds = Rect()
    private val pixels = Paint().apply { isFilterBitmap = false }

    fun blit(canvas: Canvas, image: Bitmap, rect: RectF, source: Rect? = null) {
        canvas.drawBitmap(image, source, rect, pixels)
    }

    /** Fit long menu labels while preserving the original 8px font's aspect ratio when possible. */
    fun label(canvas: Canvas, text: String, cx: Float, cy: Float, maxWidth: Float,
              height: Float, color: Int, outline: Int = 0) {
        if (text.isEmpty() || maxWidth <= 0 || height <= 0) return
        val tiles = glyphs
        if (tiles != null && text.all { it == ' ' || tiles.getOrNull(it.code - 32) != null }) {
            val h = height * 8f / 7f
            val w = min(h, maxWidth / text.length)
            val left = cx - text.length * w / 2f
            fun pass(ink: Int, stroke: Float) {
                tint.colorFilter = PorterDuffColorFilter(ink, PorterDuff.Mode.SRC_IN)
                text.forEachIndexed { i, ch ->
                    val glyph = tiles[ch.code - 32] ?: return@forEachIndexed
                    val x = left + i * w
                    val y = cy - height / 2f
                    letter.set(x, y, x + w, y + h)
                    if (stroke == 0f) canvas.drawBitmap(glyph, null, letter, tint)
                    else for (dx in -1..1) for (dy in -1..1) {
                        if (dx == 0 && dy == 0) continue
                        letter.offsetTo(x + dx * stroke, y + dy * stroke)
                        canvas.drawBitmap(glyph, null, letter, tint)
                    }
                }
            }
            if (outline != 0) pass(outline, (height * .09f).coerceAtLeast(1f))
            pass(color, 0f)
            return
        }
        val p = letters
        p.typeface = menuFont
        p.textSize = 100f
        p.textScaleX = 1f
        p.getTextBounds(text, 0, text.length, bounds)
        p.textSize *= height / bounds.height().coerceAtLeast(1)
        p.textScaleX = min(1f, maxWidth / p.measureText(text))
        p.getTextBounds(text, 0, text.length, bounds)
        val x = cx - bounds.exactCenterX()
        val y = cy - bounds.exactCenterY()
        if (outline != 0) {
            p.style = Paint.Style.STROKE
            p.strokeWidth = (height * .18f).coerceAtLeast(2f)
            p.color = outline
            canvas.drawText(text, x, y + height * .055f, p)
        }
        p.style = Paint.Style.FILL
        p.color = color
        canvas.drawText(text, x, y, p)
    }
}

/** Two DS screens side by side, with the title art on the left and menu on the right. */
internal class RushBackdrop(context: Context, private val art: RushArt) : View(context) {
    var useBlaze = false
    var showLogo = true
    var status = ""
    var footer = ""
    private val paint = Paint()

    override fun onDraw(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        if (h > w) {
            drawPortrait(canvas, w, h)
            return
        }
        val mid = w / 2
        val unit = min(w / 384, h / 192)
        canvas.drawColor(Color.WHITE)
        val image = if (useBlaze) art.blaze else art.sonic
        if (image != null) {
            val scale = maxOf(mid / image.width, h / image.height)
            val scaledH = image.height * scale
            val x = min(0f, mid - image.width * scale) * .23f
            val y = (h - scaledH) * .28f
            canvas.save()
            canvas.clipRect(0f, 0f, mid, h)
            art.blit(canvas, image, RectF(x, y, x + image.width * scale, y + scaledH))
            canvas.restore()
        } else if (art.speed != null && art.mark != null && art.ring != null && art.badge != null) {
            val scale = min((mid - 14 * unit) / 192, (h - 40 * unit) / 160)
            art.blit(canvas, art.speed, RectF(0f, 16 * unit, mid, h - 16 * unit))
            canvas.save()
            canvas.translate(mid * .47f - 96 * scale, h / 2 - 80 * scale)
            canvas.scale(scale, scale)
            art.blit(canvas, art.ring, RectF(36f, 0f, 156f, 120f))
            canvas.save()
            canvas.clipPath(Path().apply { addCircle(96f, 60f, 44.4f, Path.Direction.CW) })
            art.blit(canvas, art.badge, RectF(51.6f, 15.6f, 140.4f, 104.4f))
            canvas.restore()
            art.blit(canvas, art.mark, RectF(0f, 96f, 192f, 160f))
            canvas.restore()
        } else {
            paint.color = 0xff0756d4.toInt()
            canvas.drawRect(0f, 0f, mid, h, paint)
            canvas.save()
            canvas.clipRect(0f, 0f, mid, h)
            canvas.skew(-.45f, 0f)
            paint.color = BLUE
            for (i in 0..20) canvas.drawRect(i * unit * 24, 0f, (i * 24 + 11) * unit, h, paint)
            canvas.restore()
        }
        art.stripes?.let { art.blit(canvas, it, RectF(mid, 0f, w, h)) }
        // The bright divider follows the 16 px sawtooth of the original menu.
        for ((offset, color) in listOf(7 to CYAN, 0 to 0xff00a3eb.toInt())) {
            val path = Path()
            path.moveTo(mid + 8 * unit, 0f)
            var y = 0f
            while (y < h + 16 * unit) {
                path.lineTo(mid - (8 + offset) * unit, y)
                path.lineTo(mid - offset * unit, y + 8 * unit)
                y += 16 * unit
            }
            path.lineTo(mid + 8 * unit, h + 16 * unit)
            path.close()
            paint.color = color
            canvas.drawPath(path, paint)
        }
        if (showLogo) {
            if (art.logo != null) {
                val logoWidth = min(mid * .88f, h * .91f)
                val bottom = h - 22 * unit
                val left = (mid - logoWidth) / 2 - unit * 5
                art.blit(canvas, art.logo, RectF(left, bottom - logoWidth * .416f, left + logoWidth, bottom),
                    Rect(7, 26, 249, 127))
            } else if (art.mark == null) {
                art.label(canvas, "SONIC RUSH", mid * .47f, h * .5f, mid * .84f, 15 * unit, GOLD, INK)
            }
        }
        // Clipped two-tone rails from the results screen.
        for (bottom in listOf(false, true)) {
            canvas.save()
            if (bottom) canvas.scale(1f, -1f, 0f, h / 2)
            paint.color = 0xff062991.toInt()
            canvas.drawRect(0f, 0f, w, 9 * unit, paint)
            val rail = Path().apply {
                moveTo(0f, 9 * unit)
                lineTo(9 * unit, 9 * unit)
                lineTo(14 * unit, 4 * unit)
                lineTo(w - 14 * unit, 4 * unit)
                lineTo(w - 9 * unit, 9 * unit)
                lineTo(w, 9 * unit)
                lineTo(w, 16 * unit)
                lineTo(0f, 16 * unit)
                close()
            }
            paint.color = BLUE
            canvas.drawPath(rail, paint)
            canvas.restore()
        }
        val railY = 10 * unit
        paint.color = 0xff6dfcff.toInt()
        for (side in listOf(-1, 1)) {
            canvas.save()
            canvas.translate(mid, railY)
            canvas.scale(side * unit, unit)
            canvas.skew(.55f, 0f)
            for (x in 55..66 step 5)
                canvas.drawRect(x.toFloat(), -2.7f, x + 3f, 2.7f, paint)
            canvas.restore()
        }
        art.label(canvas, "SONIC RUSH", mid, railY, 98 * unit, unit * 7, Color.WHITE)
        art.label(canvas, status, mid * 1.55f, h - railY, mid * .69f, unit * 5.4f, GOLD)
        art.label(canvas, footer, mid * .55f, h - railY, mid * .85f, unit * 5.4f, Color.WHITE)
    }

    private fun drawPortrait(canvas: Canvas, w: Float, h: Float) {
        val split = h * .285f
        val unit = min(w / 192f, h / 384f)
        canvas.drawColor(Color.WHITE)
        val image = if (useBlaze) art.blaze else art.sonic
        if (image != null) {
            val scale = maxOf(w / image.width, split / image.height)
            val scaledW = image.width * scale
            val scaledH = image.height * scale
            val x = (w - scaledW) * .45f
            val y = (split - scaledH) * .22f
            canvas.save()
            canvas.clipRect(0f, 0f, w, split)
            art.blit(canvas, image, RectF(x, y, x + scaledW, y + scaledH))
            canvas.restore()
        } else {
            paint.color = 0xff0756d4.toInt()
            canvas.drawRect(0f, 0f, w, split, paint)
        }
        art.stripes?.let { art.blit(canvas, it, RectF(0f, split, w, h)) }
        // Horizontal cyan sawtooth divider between top title art and bottom menu panel.
        for ((offset, color) in listOf(5 to CYAN, 0 to 0xff00a3eb.toInt())) {
            val path = Path()
            path.moveTo(0f, split + 6 * unit)
            var x = 0f
            while (x < w + 16 * unit) {
                path.lineTo(x, split - (5 + offset) * unit)
                path.lineTo(x + 8 * unit, split - offset * unit)
                x += 16 * unit
            }
            path.lineTo(w + 16 * unit, split + 6 * unit)
            path.close()
            paint.color = color
            canvas.drawPath(path, paint)
        }
        if (showLogo) {
            if (art.logo != null) {
                val logoWidth = min(w * .72f, split * 1.45f)
                val logoH = logoWidth * .416f
                val left = (w - logoWidth) / 2f
                val bottom = split - 10 * unit
                art.blit(canvas, art.logo, RectF(left, bottom - logoH, left + logoWidth, bottom),
                    Rect(7, 26, 249, 127))
            } else if (art.mark == null) {
                art.label(canvas, "SONIC RUSH", w * .5f, split * .52f, w * .84f, 13 * unit, GOLD, INK)
            }
        }
        for (bottom in listOf(false, true)) {
            canvas.save()
            if (bottom) canvas.scale(1f, -1f, 0f, h / 2)
            paint.color = 0xff062991.toInt()
            canvas.drawRect(0f, 0f, w, 9 * unit, paint)
            val rail = Path().apply {
                moveTo(0f, 9 * unit)
                lineTo(9 * unit, 9 * unit)
                lineTo(14 * unit, 4 * unit)
                lineTo(w - 14 * unit, 4 * unit)
                lineTo(w - 9 * unit, 9 * unit)
                lineTo(w, 9 * unit)
                lineTo(w, 16 * unit)
                lineTo(0f, 16 * unit)
                close()
            }
            paint.color = BLUE
            canvas.drawPath(rail, paint)
            canvas.restore()
        }
        val railY = 10 * unit
        art.label(canvas, "SONIC RUSH", w / 2f, railY, 98 * unit, unit * 6.5f, Color.WHITE)
        art.label(canvas, status, w / 2f, h - railY, w * .85f, unit * 5.4f, GOLD)
    }
}

internal class RushTitle(context: Context, private val art: RushArt, private val title: String) : View(context) {
    init { contentDescription = title }

    override fun onDraw(canvas: Canvas) {
        val w = min(width.toFloat(), height * 6f)
        val h = w / 6f
        val r = RectF((width - w) / 2, (height - h) / 2, (width + w) / 2, (height + h) / 2)
        if (title == "MENU" && art.menu != null) {
            art.blit(canvas, art.menu, r)
            return
        }
        if (art.plaque != null) art.blit(canvas, art.plaque, r)
        else {
            val p = Paint()
            for (color in intArrayOf(Color.BLACK, Color.WHITE, Color.BLACK)) {
                p.color = color
                canvas.drawRoundRect(r, h * .14f, h * .14f, p)
                r.inset(h * .08f, h * .08f)
            }
        }
        art.label(canvas, title, width / 2f, height / 2f, w * .88f, h * .42f, Color.WHITE)
    }
}

/** A normal focusable Android control with the original two button plates and gold cursor. */
internal class RushButton(context: Context, private val art: RushArt,
                          private val caption: String, private val primary: Boolean,
                          private val back: Boolean = false, click: () -> Unit) : View(context) {
    init {
        isFocusable = true
        contentDescription = caption
        setOnClickListener { click() }
    }

    override fun getAccessibilityClassName() = "android.widget.Button"

    override fun drawableStateChanged() {
        super.drawableStateChanged()
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val active = isEnabled && (isPressed || isFocused || (primary && isInTouchMode))
        val w = min(width.toFloat(), height * 4.15f)
        val h = min(height.toFloat(), w * .36f)
        val cx = width / 2f
        val cy = height / 2f
        val p = Paint()
        if (back) {
            val side = min(width, height) * if (isPressed) .9f else 1f
            if (isFocused) canvas.drawColor(GOLD)
            val box = RectF(cx - side/2, cy - side/2, cx + side/2, cy + side/2)
            if (art.back != null) art.blit(canvas, art.back, box)
            else {
                p.color = INK
                box.inset(side * .06f, side * .06f)
                canvas.drawRoundRect(box, side * .12f, side * .12f, p)
                art.label(canvas, "<", cx, cy, side * .62f, side * .45f, GOLD)
            }
            return
        }
        if (isPressed) canvas.scale(.96f, .96f, cx, cy)
        val rect = RectF(cx - w/2, cy - h/2, cx + w/2, cy + h/2)
        if (active) {
            if (art.focus != null) art.blit(canvas, art.focus, rect)
            else {
                p.color = GOLD
                canvas.drawRect(rect, p)
            }
        }
        rect.inset(w * 6 / 140, h / 6)
        val plate = if (active) art.selected else art.button
        if (plate != null) art.blit(canvas, plate, rect)
        else {
            p.color = INK
            canvas.drawRect(rect, p)
            rect.inset(2f, 2f)
            p.color = if (active) BLUE else 0xff17badd.toInt()
            canvas.drawRect(rect, p)
            p.color = 0x55ffffff
            canvas.drawRect(rect.left, rect.top, rect.right, rect.top + h * .08f, p)
            p.color = 0x44001278
            canvas.drawRect(rect.left, rect.bottom - h * .1f, rect.right, rect.bottom, p)
        }
        art.label(canvas, caption, cx, cy, w * .82f, h * .293f, Color.WHITE,
            if (active) 0xff05208d.toInt() else 0xff1765b5.toInt())
    }
}

/** Uses the same track, square thumb and ON/OFF labels as the desktop mod list. */
internal class RushSwitch(context: Context, private val art: RushArt, checked: Boolean,
                          description: String, private val caption: String = "",
                          change: (Boolean) -> Unit) : CompoundButton(context) {
    init {
        // The custom theme does not give this CompoundButton a clickable style.
        isClickable = true
        isFocusable = true
        background = null
        buttonDrawable = null
        contentDescription = description
        isChecked = checked
        setOnCheckedChangeListener { _, value -> change(value) }
    }

    override fun getAccessibilityClassName() = "android.widget.Switch"

    override fun drawableStateChanged() {
        super.drawableStateChanged()
        // This switch has neither the platform background nor a button drawable.
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        val p = Paint()
        val size = min(w / 2.6f, h * .61f)
        val gap = size * .12f
        val right = w - gap * 2
        val left = right - size * 2.35f
        val top = (h - size) / 2
        if (caption.isNotEmpty()) {
            canvas.drawColor(if (isFocused || isPressed) GOLD else INK)
            p.color = BLUE
            canvas.drawRect(gap, gap, w - gap, h - gap, p)
            p.color = 0xff0053be.toInt()
            canvas.drawRect(gap, h / 2, w - gap, h - gap, p)
            art.label(canvas, caption, left * .5f, h / 2, left - gap * 5, size * .48f, Color.WHITE, INK)
        }
        p.color = if (isFocused || isPressed) GOLD else INK
        canvas.drawRect(left, top, right, top + size, p)
        p.color = if (isChecked) BLUE else 0xff143882.toInt()
        canvas.drawRect(left + gap, top + gap, right - gap, top + size - gap, p)
        val thumb = if (isChecked) right - size else left
        p.color = if (isChecked) GOLD else 0xffc2eaff.toInt()
        canvas.drawRect(thumb + gap, top + gap, thumb + size - gap, top + size - gap, p)
        val tx = if (isChecked) left + size * .70f else right - size * .70f
        art.label(canvas, if (isChecked) "ON" else "OFF", tx, h / 2, size * 1.08f, size * .37f, Color.WHITE)
    }
}

/** Cycles through named choices using the same frame and focus colors as the switches. */
internal class RushChoiceButton(context: Context, private val art: RushArt, private val caption: String,
                                private var label: String, next: () -> String) : View(context) {
    init {
        isFocusable = true
        contentDescription = "$caption, $label"
        setOnClickListener {
            label = next()
            contentDescription = "$caption, $label"
            invalidate()
        }
    }

    override fun getAccessibilityClassName() = "android.widget.Button"
    override fun drawableStateChanged() {
        super.drawableStateChanged()
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        val gap = h * .073f
        val p = Paint()
        canvas.drawColor(if (isFocused || isPressed) GOLD else INK)
        p.color = BLUE
        canvas.drawRect(gap, gap, w - gap, h - gap, p)
        p.color = 0xff0053be.toInt()
        canvas.drawRect(gap, h / 2, w - gap, h - gap, p)
        p.color = INK
        canvas.drawRect(w * .49f, gap * 2, w - gap * 2, h - gap * 2, p)
        art.label(canvas, caption, w * .244f, h / 2, w * .44f, h * .29f, Color.WHITE, INK)
        art.label(canvas, label, w * .734f, h / 2, w * .44f, h * .24f, GOLD)
    }
}

internal class RushMeter(context: Context) : View(context) {
    var fraction: Float? = null
        set(value) { field = value; invalidate() }
    private val paint = Paint()

    override fun onDraw(canvas: Canvas) {
        val cell = width / 25f
        val fill = fraction
        val pulse = (SystemClock.uptimeMillis() / 54 % 25).toInt()
        canvas.drawColor(INK)
        for (i in 0 until 25) {
            val on = if (fill == null) (pulse + 25 - i) % 25 < 6 else i < fill * 25
            paint.color = if (on) GOLD else 0xff0c56b8.toInt()
            canvas.drawRect((i + .1f) * cell, height * .15f, (i + .9f) * cell, height * .85f, paint)
        }
        if (fill == null) postInvalidateDelayed(54)
    }
}
