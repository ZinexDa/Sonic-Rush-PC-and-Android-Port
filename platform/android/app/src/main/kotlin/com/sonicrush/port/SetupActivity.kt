package com.sonicrush.port

import android.app.Activity
import android.content.Intent
import android.graphics.Rect
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.os.SystemClock
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import com.sonicrush.port.ModManagerBridge.ModInfo
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.concurrent.thread
import kotlin.math.min
import kotlin.math.roundToInt

/** The launcher stays on the task stack while SDL runs in its own process. */
class SetupActivity : Activity() {
    private enum class Page { HOME, DATA, OPTIONS, AUDIO, DISPLAY, CAMERA, HUD, CONTROLS, GAMEPAD, ASSIGN,
        MODS, DETAIL, DELETE, RESET, SAVES, CONFIRM_SAVE }
    private enum class SaveAction { IMPORT, BACKUP, RESTORE }
    private val activeSave by lazy { AssetManagerHelper.getSaveFile(this) }
    private val saves by lazy { SaveStore(activeSave) }
    private var saveAction = SaveAction.IMPORT
    private var pendingSave: ByteArray? = null
    private lateinit var root: FrameLayout
    private lateinit var art: RushArt
    private var page = Page.HOME
    private var ready = false
    private var touch = true
    private var layout = TouchLayout()
    private var audio = AudioLevels()
    private var editor: TouchEditor? = null
    private var noMods = false
    private var screen = DisplaySettings()
    private var gamepad = GamepadBindings.defaults
    private var padButton = 0
    private var mods = emptyList<ModInfo>()
    private var selected: ModInfo? = null
    private var listOffset = 0
    private var catalogError = ""
    private var message = ""
    private var busy = ""
    private var canCancel = false
    @Volatile private var cancel = false
    private var progress: Float? = null
    private var detail = ""
    private var meter: RushMeter? = null
    private var progressLabel: TextView? = null
    private var primary: View? = null
    private lateinit var pad: LauncherPad
    private val targets = linkedMapOf<MenuSpot, View>()
    private val lastFocus = mutableMapOf<Page, String>()
    private val cards = mutableListOf<ScrollView>()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        noMods = AppSettings(this).noMods
        art = RushArt(this)
        root = FrameLayout(this)
        pad = LauncherPad(root, ::navigate)
        setContentView(root)
        root.addOnLayoutChangeListener { _, l, t, r, b, ol, ot, or, ob ->
            if (r - l != or - ol || b - t != ob - ot) root.post { render() }
        }
        // Android 13+ dispatches Back through the predictive back API.
        if (android.os.Build.VERSION.SDK_INT >= 33) {
            onBackInvokedDispatcher.registerOnBackInvokedCallback(
                android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT
            ) { back() }
        }
    }

    override fun onResume() {
        super.onResume()
        if (page == Page.HOME && busy.isEmpty()) {
            ready = AssetManagerHelper.hasRequiredAssets(this)
            render()
        }
    }

    @Suppress("DEPRECATION")
    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus) pad.clear()
        if (hasFocus) window.decorView.systemUiVisibility =
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_FULLSCREEN or
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
    }

    override fun onDestroy() {
        cancel = true
        pad.close()
        super.onDestroy()
    }

    override fun onPause() {
        pad.clear()
        super.onPause()
    }

    @Deprecated("Legacy Android Back")
    override fun onBackPressed() = back()

    override fun dispatchKeyEvent(event: KeyEvent) = pad.key(event) || super.dispatchKeyEvent(event)

    override fun dispatchGenericMotionEvent(event: MotionEvent) =
        pad.motion(event) || super.dispatchGenericMotionEvent(event)

    override fun dispatchTouchEvent(event: MotionEvent): Boolean {
        if (event.actionMasked == MotionEvent.ACTION_DOWN) pad.clear()
        return super.dispatchTouchEvent(event)
    }

    private fun defaultTarget(): View? {
        val id = lastFocus[page]
        return targets.entries.firstOrNull { it.key.id == id }?.value ?: primary
    }

    private fun navigate(action: PadAction) {
        if (isFinishing || isDestroyed) return
        if (action == PadAction.BACK) return back()
        editor?.let { it.navigate(action); return }
        if (action == PadAction.NEXT || action == PadAction.PREVIOUS) {
            val sign = if (action == PadAction.NEXT) 1 else -1
            cards.firstOrNull { it.canScrollVertically(sign) }?.let {
                it.smoothScrollBy(0, sign * it.height * 3 / 4)
            }
            return
        }
        val focused = root.findFocus()
        val start = if (focused in targets.values) focused
            else if (root.isInTouchMode) primary else defaultTarget()
        val spot = targets.entries.find { it.value === start }?.key ?: return
        if (start is RushSlider && (action == PadAction.LEFT || action == PadAction.RIGHT)) {
            start.requestFocusFromTouch()
            start.incrementProgressBy(if (action == PadAction.RIGHT) 5 else -5)
            return
        }
        val next = when (action) {
            PadAction.CONFIRM -> if (start is RushSlider) spot.next(targets.keys, PadAction.DOWN) ?: spot else spot
            PadAction.MOVE -> return
            else -> spot.next(targets.keys, action) ?: spot
        }
        val view = targets.getValue(next)
        // An axis event alone doesn't take Android out of touch mode.
        view.requestFocusFromTouch()
        view.requestRectangleOnScreen(Rect(0, 0, view.width, view.height), true)
        if (busy.isEmpty() && message.isEmpty() && page != Page.DELETE &&
            page != Page.RESET && page != Page.CONFIRM_SAVE) lastFocus[page] = next.id
        if (action == PadAction.CONFIRM && start !is RushSlider) view.performClick()
    }

    private fun persistOptions(): Boolean = try {
        AppSettings(this).saveOptions(touch, layout, screen, audio, gamepad)
        true
    } catch (e: IOException) {
        message = "Could not save settings. ${e.message.orEmpty()}"
        render()
        false
    }

    private fun back() {
        when {
            busy.isNotEmpty() -> if (canCancel) {
                cancel = true
                canCancel = false
                detail = "Canceling import..."
                render()
            }
            message.isNotEmpty() -> { message = ""; render() }
            page == Page.CONTROLS -> if (editor?.back() != true) go(Page.OPTIONS)
            page == Page.ASSIGN -> go(Page.GAMEPAD)
            page == Page.CAMERA || page == Page.HUD -> {
                persistOptions()
                go(Page.DISPLAY)
            }
            page in listOf(Page.AUDIO, Page.DISPLAY, Page.GAMEPAD) -> {
                persistOptions()
                go(Page.OPTIONS)
            }
            page == Page.SAVES -> go(Page.OPTIONS)
            page == Page.CONFIRM_SAVE -> go(Page.SAVES)
            page == Page.HOME -> finish()
            page == Page.DELETE -> go(Page.DETAIL)
            page == Page.DETAIL || page == Page.RESET -> go(Page.MODS)
            else -> go(Page.HOME)
        }
    }

    private fun go(next: Page) {
        if (next != Page.CONFIRM_SAVE) pendingSave = null
        if (next == Page.DETAIL && page == Page.MODS) lastFocus.remove(Page.DETAIL)
        if (next == Page.DELETE || next == Page.RESET || next == Page.CONFIRM_SAVE) pad.clear()
        page = next
        message = ""
        render()
    }

    private fun launch() {
        if (!AssetManagerHelper.hasRequiredAssets(this)) {
            ready = false
            go(Page.DATA)
            return
        }
        startActivity(Intent(this, SonicRushActivity::class.java)
            .putExtra(SonicRushActivity.EXTRA_NO_MODS, noMods))
    }

    // Positions are fractions of the two-screen canvas. Each control remains a native
    // View, so touch, keyboard, accessibility and gamepad focus share one hierarchy.
    private val isPortrait get() = root.height > root.width
    private val unit get() = if (isPortrait) min(root.width / 192f, root.height / 384f)
        else min(root.height / 192f, root.width / 384f)

    private fun place(view: View, x: Float, y: Float, w: Float, h: Float) {
        var px = x
        var py = y
        var pw = w
        var ph = h
        if (isPortrait) {
            val singleCol = busy.isNotEmpty() || message.isNotEmpty() ||
                page in listOf(Page.HOME, Page.DELETE, Page.RESET, Page.CONFIRM_SAVE)
            if (view is RushTitle) {
                px = .14f
                py = .302f
                pw = .72f
                ph = .056f
            } else if (singleCol && x >= .45f) {
                val nx = ((x - .55f) / .42f).coerceIn(0f, 1f)
                val nw = (w / .42f).coerceAtMost(1f)
                px = .08f + nx * .84f
                pw = (nw * .84f).coerceAtMost(.92f - px)
                py = .378f + ((y - .20f) / .70f).coerceIn(0f, 1f) * .47f
                ph = (h * .58f).coerceAtLeast(.052f)
            } else if (x < .45f) {
                val nx = ((x - .03f) / .44f).coerceIn(0f, 1f)
                val nw = (w / .44f).coerceAtMost(1f)
                px = .03f + nx * .455f
                pw = (nw * .455f).coerceAtMost(.485f - px)
                py = .372f + ((y - .10f) / .80f).coerceIn(0f, 1f) * .485f
                ph = (h * .57f).coerceAtLeast(.052f)
            } else {
                val nx = ((x - .55f) / .42f).coerceIn(0f, 1f)
                val nw = (w / .42f).coerceAtMost(1f)
                px = .515f + nx * .455f
                pw = (nw * .455f).coerceAtMost(.97f - px)
                py = .372f + ((y - .10f) / .80f).coerceIn(0f, 1f) * .485f
                ph = (h * .57f).coerceAtLeast(.052f)
            }
        }
        val params = FrameLayout.LayoutParams((pw * root.width).roundToInt(), (ph * root.height).roundToInt())
        params.leftMargin = (px * root.width).roundToInt()
        params.topMargin = (py * root.height).roundToInt()
        root.addView(view, params)
    }

    private fun button(text: String, y: Float, main: Boolean = false,
                       center: Float = .758f, w: Float = .412f, click: () -> Unit) {
        val view = RushButton(this, art, text, main, click = click)
        if (main) primary = view
        val column = if (center < .5f) 0 else 1
        // On Mods, enter the right panel from its top. Choosing a row by pixel
        // distance would skip the global switch and the first mod on long lists.
        val row = if (page == Page.MODS && column == 0) {
            if (main) 247 else 451
        } else (y * 1000).roundToInt()
        val id = if (page == Page.DETAIL && !main) text else "$column/$row"
        targets[MenuSpot(id, column, row)] = view
        place(view, center - w / 2, y, w, .166f)
    }

    private fun title(text: String) = place(RushTitle(this, art, text), .575f, .103f, .366f, .12f)

    private fun textView(value: String, size: Float, color: Int = INK) = TextView(this).apply {
        text = value
        typeface = Typeface.DEFAULT_BOLD
        setTextSize(TypedValue.COMPLEX_UNIT_PX, unit * (if (isPortrait) size * .86f else size))
        setTextColor(color)
        gravity = Gravity.CENTER
        includeFontPadding = false
        setLineSpacing(unit, 1f)
    }

    private fun panel(color: Int, border: Int = INK) = GradientDrawable().apply {
        setColor(color)
        setStroke((unit * 1.4f).roundToInt(), border)
        cornerRadius = unit * 4
    }

    private fun card(text: String, y: Float, h: Float, left: Boolean = false, size: Float = 8f) {
        val pad = (unit * 6).roundToInt()
        val scroll = ScrollView(this).apply {
            isFocusable = false
            background = panel(0xf6ffffff.toInt())
            isFillViewport = true
            addView(textView(text, size).apply { setPadding(pad, pad, pad, pad) })
        }
        cards.add(scroll)
        place(scroll, if (left) .035f else .56f, y, .395f, h)
    }

    private fun render() {
        if (root.width == 0 || root.height == 0) return
        if (page == Page.CONTROLS && editor != null) return
        pad.clear()
        targets.clear()
        cards.clear()
        root.removeAllViews()
        editor = null
        primary = null
        meter = null
        progressLabel = null
        if (page == Page.CONTROLS) {
            val view = TouchEditor(this, art, layout, screen, touch) { changed, enabled ->
                touch = enabled
                layout = changed
                if (persistOptions()) go(Page.OPTIONS)
            }
            editor = view
            root.addView(view)
            return
        }
        val loading = busy.isNotEmpty()
        val overlay = loading || message.isNotEmpty()
        val home = page == Page.HOME && !overlay
        root.addView(RushBackdrop(this, art).apply {
            useBlaze = page in listOf(Page.MODS, Page.DETAIL, Page.DELETE, Page.RESET)
            showLogo = overlay || home
            status = when {
                !ready -> "EUR ROM REQUIRED"
                noMods -> "MODS OFF"
                mods.isNotEmpty() -> "MODS  ${mods.count { it.enabled }} / ${mods.size}"
                else -> "GAME READY"
            }
            footer = when {
                loading && canCancel -> "B  CANCEL"
                loading -> "LOADING"
                home -> "A  SELECT      B  EXIT"
                else -> "A  SELECT      B  BACK"
            }
        })
        when {
            loading -> drawProgress()
            message.isNotEmpty() -> {
                title("NOTICE")
                card(message, .27f, .39f)
                button("OK", .703f, true) { back() }
            }
            else -> when (page) {
                Page.CONTROLS -> Unit // Full-screen editor above
                Page.HOME -> drawHome()
                Page.DATA -> drawData()
                Page.OPTIONS -> drawOptions()
                Page.AUDIO -> drawAudio()
                Page.DISPLAY -> drawDisplay()
                Page.CAMERA -> drawCamera()
                Page.HUD -> drawHud()
                Page.GAMEPAD, Page.ASSIGN -> drawGamepad()
                Page.SAVES -> drawSaves()
                Page.CONFIRM_SAVE -> drawSaveConfirmation()
                Page.MODS -> drawMods()
                Page.DETAIL -> drawDetails()
                Page.DELETE -> {
                    title("REMOVE MOD")
                    card("Remove “${selected?.name}”?\nYour original ZIP or folder will stay intact.", .255f, .255f)
                    button("CANCEL", .535f, true) { back() }
                    button("REMOVE MOD", .713f) {
                        val id = selected?.id ?: return@button
                        refreshMods("Removing mod") { ModManagerBridge.remove(this, id); null }
                    }
                }
                Page.RESET -> {
                    title("RESET LOAD ORDER")
                    card("Disable all mods and reset the load order? Your mods will stay installed.", .255f, .255f)
                    button("CANCEL", .535f, true) { back() }
                    button("DISABLE ALL", .713f) {
                        refreshMods("Disabling all mods") { ModManagerBridge.setEnabledOrder(this, emptyList()); null }
                    }
                }
            }
        }
        if (!home && !loading) {
            if (isPortrait) {
                val side = min(root.width * .15f, root.height * .072f)
                val params = FrameLayout.LayoutParams(side.roundToInt(), side.roundToInt())
                params.leftMargin = ((root.width - side) / 2f).roundToInt()
                params.topMargin = (root.height * .872f).roundToInt()
                root.addView(RushButton(this, art, "Back", false, back = true) { back() }, params)
            } else {
                val side = min(root.height * .147f, root.width * .095f)
                val bw = side / root.width
                place(RushButton(this, art, "Back", false, back = true) { back() },
                    .496f - bw / 2, .745f, bw, side / root.height)
            }
        }
        if (!root.isInTouchMode) defaultTarget()?.requestFocus()
    }

    private fun drawHome() {
        title("MENU")
        button(if (ready) "PLAY" else "IMPORT .NDS", .238f, true) {
            if (ready) launch() else pick(REQ_NDS)
        }
        button("MODS", .403f) {
            listOffset = 0
            refreshMods("Loading mods")
        }
        button("GAME DATA", .568f) { go(Page.DATA) }
        button("OPTIONS", .733f) {
            loadOptions()
            go(Page.OPTIONS)
        }
    }

    private fun loadOptions() {
        val settings = AppSettings(this)
        touch = settings.touchEnabled
        layout = settings.touchLayout()
        screen = settings.displaySettings
        gamepad = settings.gamepad
        audio = settings.audio
    }

    private fun drawData() {
        title("GAME DATA")
        if (ready) {
            card("Game data is ready.\nImporting again replaces your game data.", .251f, .27f)
        } else {
            card("Select a European Sonic Rush ROM (ASCP, rev. 0). You need 650 MB of free space.", .251f, .27f)
        }
        card("Game folder\n${AssetManagerHelper.getDiscDir(this).absolutePath}", .687f, .2f, true, 7f)
        button("IMPORT .NDS", .565f, true) { pick(REQ_NDS) }
        button("SELECT FOLDER", .73f) { pick(REQ_DISC) }
    }

    private fun drawOptions() {
        title("OPTIONS")
        button("DISPLAY", .234f, center = .233f, w = .394f) { go(Page.DISPLAY) }
        button("AUDIO", .403f, center = .233f, w = .394f) { go(Page.AUDIO) }
        button("SAVE DATA", .57f, center = .233f, w = .394f) {
            task("Checking save data", job = { saves.acquire().close() }) { go(Page.SAVES) }
        }
        button("EXPORT LOGS", .733f, center = .233f, w = .394f) { pick(REQ_LOGS) }
        button("TOUCH CONTROLS  " + if (touch) "ON" else "OFF", .234f, true) {
            touch = !touch
            if (persistOptions()) render()
        }
        button("EDIT CONTROLS", .403f) { go(Page.CONTROLS) }
        button("GAMEPAD", .57f) { go(Page.GAMEPAD) }
        button("SAVE", .733f) {
            if (persistOptions()) go(Page.HOME)
        }
    }

    private fun displayRow(name: String, y: Float, control: View, enabled: Boolean = true) {
        if (enabled) {
            if (primary == null) primary = control
            targets[MenuSpot(name, 1, (y * 1000).roundToInt())] = control
        } else {
            control.isEnabled = false
            control.isFocusable = false
            control.alpha = .58f
        }
        place(control, .558f, y, .408f, if (page == Page.DISPLAY) .113f else .127f)
    }

    private fun choice(option: DisplayOption, y: Float, enabled: Boolean = true) {
        val value = if (enabled) screen.label(option) else if (option == DisplayOption.WIDE) "OFF" else "DUAL"
        val control = RushChoiceButton(this, art, option.title, value) {
            screen = screen.next(option)
            if (persistOptions() && option == DisplayOption.WIDE) render()
            screen.label(option)
        }
        displayRow(option.title, y, control, enabled)
    }

    private fun drawDisplay() {
        title("DISPLAY")
        val tip = when {
            screen.dualScreen -> "Dual Screen overrides Widescreen, stage camera and Fill Screen."
            !screen.classic -> "Widescreen shows more of the stage. Auto fits your screen up to 21:9."
            else -> "Fill stretches the classic 4:3 view. Widescreen shows more of the stage."
        }
        card("$tip\n120 FPS is experimental.\nChanges save automatically.",
            .11f, .27f, left = true, size = 7.1f)
        button("CAMERA", .394f, center = .233f, w = .394f) { go(Page.CAMERA) }
        button("HUD", .56f, center = .233f, w = .394f) { go(Page.HUD) }
        button("DEFAULTS", .726f, center = .233f, w = .394f) {
            screen = DisplaySettings()
            lastFocus.remove(Page.DISPLAY)
            if (persistOptions()) render()
        }
        displayRow("120 FPS", .234f, RushSwitch(this, art, screen.fps120, "120 FPS", "120 FPS") {
            screen = screen.copy(fps120 = it)
            persistOptions()
        })
        displayRow("DUAL SCREEN", .356f, RushChoiceButton(this, art, "DUAL SCREEN", screen.dualLabel) {
            screen = screen.nextLayout()
            if (persistOptions()) render()
            screen.dualLabel
        })
        choice(DisplayOption.WIDE, .478f, !screen.dualScreen)
        displayRow("FILL SCREEN", .60f, RushSwitch(this, art, screen.useFill, "FILL SCREEN", "FILL SCREEN") {
            screen = screen.copy(fill = it)
            persistOptions()
        }, screen.classic)
        button("DONE", .726f) { if (persistOptions()) go(Page.OPTIONS) }
    }

    private fun drawCamera() {
        title("CAMERA")
        val tip = if (screen.dualScreen) "Dual Screen uses the two DS cameras. Turn it off to change stage framing and zoom."
        else "Adaptive looks ahead as you move. DS follows the active DS screen. Center keeps your character near the middle."
        card("$tip\n\nHigher zoom values show more of the stage. Narrow rooms may limit the view. Boss Zoom applies to regular 3D boss arenas.",
            .215f, .67f, left = true, size = 7.4f)
        choice(DisplayOption.CAMERA, .261f, !screen.dualScreen)
        choice(DisplayOption.ZOOM, .418f, !screen.dualScreen)
        choice(DisplayOption.BOSS_ZOOM, .575f)
        button("DONE", .725f) { go(Page.DISPLAY) }
    }

    private fun drawHud() {
        title("HUD")
        card("Classic keeps the HUD in the central 4:3 area. Edges uses the full view.\n\nMinimal keeps rings and boost. Hidden clears the counters. Boss health, required prompts and touch controls stay visible.",
            .215f, .67f, left = true, size = 7.4f)
        choice(DisplayOption.HUD_SCALE, .261f)
        choice(DisplayOption.HUD_POSITION, .418f)
        choice(DisplayOption.HUD_MODE, .575f)
        button("DONE", .725f) { go(Page.DISPLAY) }
    }

    private fun drawGamepad() {
        val buttons = GamepadBindings.buttons
        val actions = GamepadBindings.actions
        val assigning = page == Page.ASSIGN
        title(if (assigning) "BIND " + buttons[padButton].uppercase() else "GAMEPAD")
        if (assigning) {
            card("Choose a game action for ${buttons[padButton]}. If this is the only button for ${actions[gamepad[padButton]]}, its action moves to the button shown.",
                .365f, .33f, left = true, size = 7.3f)
            button("CANCEL", .725f, center = .233f, w = .394f) { back() }
        } else {
            card("Select a button to change it. A, B, X, Y are bottom, right, left, top. Movement and launcher controls stay fixed.\n\nChanges save automatically.",
                .12f, .398f, left = true, size = 7.2f)
            button("DEFAULTS", .547f, center = .233f, w = .394f) {
                gamepad = GamepadBindings.defaults
                lastFocus.remove(Page.GAMEPAD)
                if (persistOptions()) render()
            }
            button("DONE", .725f, center = .233f, w = .394f) { if (persistOptions()) go(Page.OPTIONS) }
        }
        val rows = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        val scroll = ScrollView(this).apply {
            addView(rows)
            isVerticalScrollBarEnabled = true
            isScrollbarFadingEnabled = false
        }
        cards.add(scroll)
        val choices = if (assigning) actions else buttons
        choices.forEachIndexed { index, label ->
            val description = if (assigning) {
                val other = gamepad.swapWith(padButton, index)
                when {
                    index == gamepad[padButton] -> "Current"
                    other != null -> "Swap with ${buttons[other]}"
                    else -> "Assign"
                }
            } else actions[gamepad[index]]
            val base = if (index % 2 == 0) 0xfff4fcff.toInt() else 0xffd5f5ff.toInt()
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                isFocusable = true
                contentDescription = "$label, $description"
                background = panel(base)
                setOnFocusChangeListener { _, focused -> background = panel(if (focused) GOLD else base) }
                setOnClickListener {
                    if (assigning) {
                        gamepad = gamepad.assign(padButton, index)
                        if (persistOptions()) go(Page.GAMEPAD)
                    } else {
                        padButton = index
                        lastFocus[Page.GAMEPAD] = "pad/$index"
                        lastFocus[Page.ASSIGN] = "pad/${gamepad[index]}"
                        go(Page.ASSIGN)
                    }
                }
            }
            val badge = textView(label, 7.4f, 0xffffffff.toInt()).apply { background = panel(INK) }
            row.addView(badge, LinearLayout.LayoutParams(0, -1, if (assigning) .54f else .28f))
            row.addView(textView(description, 7.4f), LinearLayout.LayoutParams(0, -1, if (assigning) .46f else .72f))
            val id = "pad/$index"
            targets[MenuSpot(id, 1, 247 + 143 * index)] = row
            if (primary == null || lastFocus[page] == id) primary = row
            rows.addView(row, LinearLayout.LayoutParams(-1, (unit * 26).roundToInt()).apply {
                bottomMargin = (unit * 1.5f).roundToInt()
            })
        }
        place(scroll, .558f, .247f, .408f, .641f)
        val selectedRow = primary
        scroll.post { selectedRow?.let { scroll.scrollTo(0, it.top - scroll.height / 3) } }
    }

    private fun drawAudio() {
        title("AUDIO")
        card("Drag a slider or press left and right to adjust the game volume.\n\nChanges save automatically. The in-game volume settings still apply.",
            .495f, .39f, left = true)
        fun level(name: String, value: Int, y: Float, update: (Int) -> Unit): RushSlider {
            place(View(this).apply { background = panel(0xf6ffffff.toInt()) }, .56f, y, .395f, .211f)
            val label = textView("$name   $value%", 8.5f)
            place(label, .56f, y + .012f, .395f, .078f)
            val slider = RushSlider(this).apply {
                contentDescription = name
                max = 100
                progress = value
                setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                    override fun onProgressChanged(bar: SeekBar, progress: Int, fromUser: Boolean) {
                        label.text = "$name   $progress%"
                        update(progress)
                        if (!fromUser) persistOptions()
                    }
                    override fun onStartTrackingTouch(bar: SeekBar) {}
                    override fun onStopTrackingTouch(bar: SeekBar) { persistOptions() }
                })
            }
            targets[MenuSpot(name, 1, (y * 1000).roundToInt())] = slider
            place(slider, .565f, y + .084f, .385f, .111f)
            return slider
        }
        val music = level("MUSIC", audio.music, .245f) { audio = audio.copy(music = it) }
        val sfx = level("SFX", audio.sfx, .478f) { audio = audio.copy(sfx = it) }
        primary = music
        button("DONE", .725f) {
            audio = AudioLevels(music.progress, sfx.progress)
            if (persistOptions()) go(Page.OPTIONS)
        }
    }

    private fun drawSaves() {
        title("SAVE DATA")
        val format = SimpleDateFormat("yyyy-MM-dd  HH:mm", Locale.US)
        fun stamp(time: Long) = if (time > 0) format.format(Date(time)) else "None"
        card("Current save   ${stamp(activeSave.lastModified())}\nBackup   ${stamp(saves.backup.lastModified())}\n\nTransfer a .sav between PC and Android. Backups stay on this device.",
            .53f, .352f, left = true, size = 7.4f)
        button("IMPORT SAVE", .238f, true) { pick(REQ_SAVE_IMPORT) }
        button("EXPORT SAVE", .403f) {
            // Reject absent or damaged saves before the provider creates a document.
            task("Checking save", job = { saves.readSave() }) { pick(REQ_SAVE_EXPORT) }
        }
        button("BACKUP SAVE", .568f) {
            if (saves.backup.exists()) confirmSave(SaveAction.BACKUP) else makeBackup()
        }
        button("RESTORE BACKUP", .733f) {
            task("Checking backup", job = { saves.readBackup() }) { confirmSave(SaveAction.RESTORE, it) }
        }
    }

    private fun confirmSave(action: SaveAction, bytes: ByteArray? = null) {
        saveAction = action
        pendingSave = bytes
        go(Page.CONFIRM_SAVE)
    }

    private fun drawSaveConfirmation() {
        val caption = when (saveAction) {
            SaveAction.IMPORT -> "IMPORT SAVE"
            SaveAction.BACKUP -> "BACKUP SAVE"
            SaveAction.RESTORE -> "RESTORE BACKUP"
        }
        title(caption)
        val prompt = when {
            saveAction == SaveAction.BACKUP -> "Replace your backup with the current save?"
            !activeSave.exists() -> "Use this file as your current save?"
            else -> "Replace your current save? Your current progress will become the new backup."
        }
        card(prompt, .255f, .255f)
        button("CANCEL", .535f, true) { back() }
        button(caption, .713f) {
            if (saveAction == SaveAction.BACKUP) {
                makeBackup()
            } else {
                val image = pendingSave ?: return@button
                task("Updating save", job = { saves.install(image) }) { result ->
                    val done = if (saveAction == SaveAction.RESTORE) "Backup restored." else "Save imported."
                    saveNotice(when (result) {
                        SaveStore.Result.CREATED -> done
                        SaveStore.Result.SAME -> "This save is already in use. Your backup is unchanged."
                        SaveStore.Result.REPLACED -> "$done Your previous progress is now the backup."
                        SaveStore.Result.PRESERVED_DAMAGED -> "$done The damaged save was kept separately."
                    })
                }
            }
        }
    }

    private fun makeBackup() {
        task("Backing up save", job = { saves.backUp() }) {
            saveNotice("Backup saved on this device.")
        }
    }

    private fun saveNotice(notice: String) {
        pendingSave = null
        page = Page.SAVES
        message = notice
        render()
    }

    private fun saveDocument(request: Int, uri: Uri?) {
        // The OS may have recreated this Activity while the provider was open.
        if (page != Page.SAVES) loadOptions()
        page = Page.SAVES
        if (uri == null || uri.scheme != "content") {
            saveNotice("Choose a document in the system file picker.")
        } else if (request == REQ_SAVE_IMPORT) {
            task("Checking save", job = {
                try {
                    contentResolver.openInputStream(uri)?.use { SaveImage.readImport(it) }
                        ?: throw IOException()
                } catch (e: SaveImage.Invalid) {
                    throw e
                } catch (e: Exception) {
                    throw IOException("Could not read the selected file. Try a local copy.", e)
                }
            }) { confirmSave(SaveAction.IMPORT, it) }
        } else {
            task("Exporting save", job = {
                val bytes = saves.readSave()
                try {
                    contentResolver.openOutputStream(uri, "wt")?.use { it.write(bytes) }
                        ?: throw IOException()
                } catch (e: Exception) {
                    throw IOException("Could not export the save. Try another folder or check free space.", e)
                }
            }) { saveNotice("Save exported. Import the .sav in Save Data on your other device.") }
        }
    }

    private fun drawMods() {
        title("MODS")
        button("+ ZIP", .547f, true, .233f, .394f) { pick(REQ_ZIP) }
        button("+ FOLDER", .72f, center = .233f, w = .394f) { pick(REQ_MOD_FOLDER) }
        val skip = RushSwitch(this, art, noMods, "Play without mods", "PLAY WITHOUT MODS") { enabled ->
            try {
                AppSettings(this).saveNoMods(enabled)
                noMods = enabled
            } catch (e: IOException) {
                message = "Could not save settings. ${e.message.orEmpty()}"
            }
            render()
        }
        place(skip, .558f, .247f, .408f, .127f)
        targets[MenuSpot("skip", 1, 247)] = skip
        if (catalogError.isNotEmpty()) {
            card(catalogError, .399f, .264f)
            button("RESET LOAD ORDER", .697f) { go(Page.RESET) }
        } else if (mods.isEmpty()) {
            card("No mods installed.\n\nChoose a ZIP or folder containing mod.ini and disc/. Use the switch beside a mod to enable it.", .40f, .45f)
        } else {
            val active = mods.count { it.enabled }
            val summary = if (noMods) "Skipping all mods • Your choices are saved"
                else "$active of ${mods.size} enabled • Highest priority first"
            place(textView(summary, 6.6f), .55f, .382f, .412f, .062f)
            val rows = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
            val scroll = object : ScrollView(this) {
                override fun onScrollChanged(l: Int, t: Int, oldl: Int, oldt: Int) {
                    super.onScrollChanged(l, t, oldl, oldt)
                    listOffset = t
                }
            }.apply { addView(rows) }
            var rank = 0
            for ((index, mod) in mods.withIndex()) {
                val state = when {
                    mod.error.isNotBlank() -> "Error"
                    mod.enabled -> "#${++rank}"
                    else -> ""
                }
                val name = mod.name.ifEmpty { mod.id.ifEmpty { mod.folder } }
                val conflict = if (mod.shadowed > 0) "  ·  ${mod.shadowed} overridden" else ""
                val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
                val label = textView("$state   $name$conflict".trimStart(), 7.4f).apply {
                    isFocusable = true
                    gravity = Gravity.START or Gravity.CENTER_VERTICAL
                    maxLines = 2
                    ellipsize = android.text.TextUtils.TruncateAt.END
                    val pad = (unit * 7).roundToInt()
                    setPadding(pad, 0, pad, 0)
                    val color = when {
                        mod.error.isNotEmpty() -> 0xffffc9cc.toInt()
                        mod.shadowed > 0 -> 0xffffea91.toInt()
                        mod.enabled -> 0xff61e7ff.toInt()
                        else -> 0xfaffffff.toInt()
                    }
                    row.background = panel(color)
                    setOnFocusChangeListener { _, focused -> row.background = panel(if (focused) GOLD else color) }
                    setOnClickListener {
                        listOffset = scroll.scrollY
                        selected = mod
                        go(Page.DETAIL)
                    }
                }
                val rowNumber = 451 + 156 * index
                targets[MenuSpot("mod/${mod.folder}", 1, rowNumber)] = label
                row.addView(label, LinearLayout.LayoutParams(0, -1, 1f))
                if (mod.error.isEmpty()) {
                    val toggle = RushSwitch(this, art, mod.enabled, name) {
                        listOffset = scroll.scrollY
                        changeOrder(mod, 0, stayInList = true)
                    }
                    targets[MenuSpot("switch/${mod.folder}", 2, rowNumber)] = toggle
                    row.addView(toggle, LinearLayout.LayoutParams((unit * 51).roundToInt(), -1))
                }
                rows.addView(row, LinearLayout.LayoutParams(-1, (unit * 27).roundToInt()).apply {
                    bottomMargin = (unit * 3).roundToInt()
                })
            }
            place(scroll, .558f, .451f, .408f, .442f)
            scroll.post { if (!scroll.hasFocus()) scroll.scrollTo(0, listOffset) }
        }
    }

    private fun drawDetails() {
        val mod = selected ?: return
        title("MOD DETAILS")
        val rank = mods.filter { it.enabled }.indexOf(mod)
        val total = mods.count { it.enabled }
        val about = buildString {
            appendLine(mod.name.ifEmpty { mod.id.ifEmpty { mod.folder } })
            appendLine(listOf(mod.author, mod.version).filter { it.isNotBlank() }.joinToString(" • "))
            if (mod.enabled) appendLine("Priority ${rank + 1} of $total")
            append(if (mod.files == 1) "1 file" else "${mod.files} files")
            if (mod.shadowed > 0) append("\nOverridden by higher-priority mods  ${mod.shadowed} of ${mod.files}")
            if (mod.error.isNotEmpty()) append("\n${mod.error}")
            if (mod.description.isNotBlank()) append("\n\n${mod.description}")
        }
        card(about, .394f, .473f, true)
        if (mod.error.isNotEmpty()) {
            card("Mod unavailable. Check its files and ID.", .26f, .23f)
            button("RESET LOAD ORDER", .534f, true) { go(Page.RESET) }
        } else {
            button(if (mod.enabled) "DISABLE" else "ENABLE", .244f, true) { changeOrder(mod, 0) }
            if (rank > 0) button("MOVE UP", .41f) { changeOrder(mod, -1) }
            if (rank >= 0 && rank + 1 < total) button("MOVE DOWN", if (rank == 0) .41f else .575f) { changeOrder(mod, 1) }
            if (!mod.enabled || total == 1) {
                val hint = when {
                    noMods -> "Play without mods is on. Turn it off in Mods to load enabled mods."
                    mod.enabled -> "This mod will load the next time you play."
                    else -> "This mod is off. Enable it before starting the game."
                }
                card(hint, .44f, .219f)
            }
        }
        if (mod.managed) button("REMOVE MOD", .739f) { go(Page.DELETE) }
        else card("Installed manually in ${mod.folder}", .729f, .154f, size = 7f)
    }

    private fun changeOrder(mod: ModInfo, move: Int, stayInList: Boolean = false) {
        val order = mods.filter { it.enabled }.map { it.id }.toMutableList()
        if (move == 0) {
            if (mod.enabled) order.remove(mod.id) else order.add(mod.id)
        } else {
            val at = order.indexOf(mod.id)
            order.add(at + move, order.removeAt(at))
        }
        refreshMods("Saving load order") {
            ModManagerBridge.setEnabledOrder(this, order)
            if (stayInList) null else mod.id
        }
    }

    private fun refreshMods(stage: String, change: () -> String? = { null }) {
        task(stage, job = {
            val focusId = change()
            val catalog = runCatching { ModManagerBridge.list(this) }
            focusId to catalog
        }) { (id, catalog) ->
            catalogError = catalog.exceptionOrNull()?.message.orEmpty()
            mods = catalog.getOrDefault(emptyList())
            selected = mods.find { it.id == id }
            go(if (selected == null) Page.MODS else Page.DETAIL)
        }
    }

    private fun drawProgress() {
        title("LOADING")
        val pct = progress?.let { "  ${(it * 100).roundToInt()}%" }.orEmpty()
        val label = textView("$busy$pct\n$detail", 7.8f).apply {
            maxLines = 4
            ellipsize = android.text.TextUtils.TruncateAt.END
        }
        progressLabel = label
        place(label, .559f, .275f, .397f, .26f)
        val bar = RushMeter(this).apply { fraction = progress }
        meter = bar
        place(bar, .574f, .564f, .369f, .062f)
        if (canCancel) button("CANCEL", .702f, true) { back() }
    }

    private fun report(text: String, fraction: Float? = null) {
        runOnUiThread {
            if (cancel || isFinishing || isDestroyed) return@runOnUiThread
            detail = text
            progress = fraction
            meter?.fraction = progress
            val pct = fraction?.let { "  ${(it * 100).roundToInt()}%" }.orEmpty()
            progressLabel?.text = "$busy$pct\n$text"
        }
    }

    private fun <T> task(stage: String, cancellable: Boolean = false,
                         job: () -> T, complete: (T) -> Unit) {
        if (busy.isNotEmpty()) return
        busy = stage
        canCancel = cancellable
        cancel = false
        progress = null
        detail = ""
        message = ""
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        render()
        thread(name = "srdc-launcher") {
            val result = runCatching(job)
            runOnUiThread {
                if (isDestroyed || isFinishing) return@runOnUiThread
                window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                busy = ""
                ready = AssetManagerHelper.hasRequiredAssets(this)
                result.fold(complete) {
                    message = if (cancel) "Import canceled." else "$stage\n${it.message ?: "Could not read files"}"
                    render()
                }
            }
        }
    }

    private fun pick(request: Int) {
        val tree = request == REQ_DISC || request == REQ_MOD_FOLDER
        val intent = when {
            request == REQ_LOGS || request == REQ_SAVE_EXPORT -> Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = if (request == REQ_LOGS) "text/plain" else "application/octet-stream"
                putExtra(Intent.EXTRA_TITLE, if (request == REQ_LOGS)
                    "SonicRush-Android-${System.currentTimeMillis()}.txt" else "sonicrush.sav")
                addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
            }
            tree -> Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
            else -> Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "*/*" // Some providers do not recognize .nds or .zip.
            }
        }
        if (request != REQ_LOGS && request != REQ_SAVE_EXPORT) intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        try {
            @Suppress("DEPRECATION")
            startActivityForResult(intent, request)
        } catch (e: android.content.ActivityNotFoundException) {
            message = "Could not open the system file picker."
            render()
        } catch (e: SecurityException) {
            message = "Access to the system file picker was denied."
            render()
        }
    }

    @Deprecated("Activity result without an AndroidX Activity dependency")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQ_SAVE_IMPORT || requestCode == REQ_SAVE_EXPORT) {
            if (resultCode == RESULT_OK) saveDocument(requestCode, data?.data)
            else render()
            return
        }
        if (resultCode != RESULT_OK) return
        if (requestCode == REQ_LOGS) {
            val destination = data?.data
            if (destination == null || destination.scheme != "content") {
                message = "Choose a location in the system file picker to save your report."
                render()
                return
            }
            task("Exporting logs", job = {
                try {
                    Diagnostics.export(this, destination)
                } catch (e: Exception) {
                    // A document provider's error may contain private paths or URIs.
                    throw IOException("Could not save the report. Try another folder or check free space.", e)
                }
            }) { hasLogs ->
                message = if (hasLogs) "Report saved. Review the text file before sharing it."
                    else "Report saved without game logs. Run the game first to include session details."
                render()
            }
            return
        }
        val uri = data?.data ?: return
        when (requestCode) {
            REQ_NDS, REQ_DISC -> importGame(uri, requestCode == REQ_NDS)
            REQ_ZIP -> refreshMods("Installing ZIP") { ModManagerBridge.installZip(this, uri) }
            REQ_MOD_FOLDER -> refreshMods("Installing mod") { ModManagerBridge.installFolder(this, uri) }
        }
    }

    private fun importGame(uri: Uri, fromRom: Boolean) {
        task("Importing game data", cancellable = true, job = {
            var lastUpdate = 0L
            if (fromRom) {
                val result = RomImporterBridge.importNdsFromUri(this, uri, verifySha1 = true) { stage, cur, total, item ->
                    val now = SystemClock.uptimeMillis()
                    if (now - lastUpdate >= 90L || (total > 0 && cur >= total)) {
                        lastUpdate = now
                        val fraction = if (total > 0) (cur.toFloat() / total).coerceIn(0f, 1f) else null
                        report("$stage\n$item", fraction)
                    }
                    cancel
                }
                if (!result.isSuccess) throw IOException(result.message)
            } else {
                AssetManagerHelper.importFromTreeUri(this, uri) { files, bytes, name ->
                    if (cancel) throw IOException("Import canceled")
                    val now = SystemClock.uptimeMillis()
                    if (now - lastUpdate >= 90L) {
                        lastUpdate = now
                        val count = if (files == 1) "1 file" else "$files files"
                        report("$count • ${bytes / (1024 * 1024)} MB\n$name")
                    }
                }
            }
            if (!AssetManagerHelper.hasRequiredAssets(this)) throw IOException("The selected folder is missing game files.")
        }) {
            art = RushArt(this)
            go(Page.HOME)
            launch()
        }
    }

    private companion object {
        const val REQ_NDS = 1001
        const val REQ_DISC = 1002
        const val REQ_ZIP = 1003
        const val REQ_MOD_FOLDER = 1004
        const val REQ_LOGS = 1005
        const val REQ_SAVE_IMPORT = 1006
        const val REQ_SAVE_EXPORT = 1007
    }
}
