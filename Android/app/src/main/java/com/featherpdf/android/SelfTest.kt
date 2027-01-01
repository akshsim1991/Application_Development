package com.featherpdf.android

import android.graphics.Bitmap
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.InputDevice
import android.view.MotionEvent
import com.featherpdf.engine.Engine
import java.io.File
import java.io.FileOutputStream

/**
 * The build check on an emulator (.github/workflows/android.yml): opens a document from the app's own folder and goes
 * through the screen as a person would (edit mode, a paragraph changed, a highlight, a note, a pen stroke drawn with
 * touches, finding, night colours, undo and redo, saving; then exporting as PowerPoint and pictures, blurring out words,
 * a heading swept with the Blur tool and a chart, finding sensitive information and redacting it, and Scan to PDF with a
 * photograph in place of the camera's), writing report.txt and pictures of the screen into `out`.
 * Started only by ViewerActivity's EXTRA_PATH with a file inside the app's own folder.
 */
class SelfTest(private val a: ViewerActivity, private val out: File) {
    private val main = Handler(Looper.getMainLooper())
    private val lines = ArrayList<String>()
    private class Step(val name: String, val ready: () -> Boolean, val action: () -> Unit)
    private val steps = ArrayList<Step>()
    private var fails = 0

    private fun check(what: String, ok: Boolean) {
        lines.add((if (ok) "ok   " else "FAIL ") + what)
        if (!ok) fails++
    }

    private fun shot(name: String) {
        runCatching {
            val b = a.screenshot()
            FileOutputStream(File(out, "$name.png")).use { b.compress(Bitmap.CompressFormat.PNG, 100, it) }
            b.recycle()
        }.onFailure { lines.add("note picture $name: ${it.message}") }
    }

    private fun intExtra(name: String, default: List<Float>): List<Float> =
        a.intent.getStringExtra(name)?.split(' ')?.mapNotNull { it.toFloatOrNull() }?.takeIf { it.size == default.size } ?: default

    private fun step(name: String, action: () -> Unit) { steps.add(Step(name, { true }, action)) }
    /** A step run once `ready` (or after 30 seconds: it then checks what it finds). */
    private fun stepWhen(name: String, ready: () -> Boolean, action: () -> Unit) { steps.add(Step(name, ready, action)) }

    /** Runs the steps one after another, each once the work in the background is done and the pages on screen are drawn
     *  (or after a few seconds). */
    private fun next(i: Int, waited: Long = 0) {
        if (i >= steps.size) { finish(); return }
        val st = steps[i]
        if ((a.busyNow || !st.ready()) && waited < 30000) { main.postDelayed({ next(i, waited + 200) }, 200); return }
        if (!a.documentView.settled && waited < 8000) { main.postDelayed({ next(i, waited + 200) }, 200); return }
        runCatching(st.action).onFailure { check("${st.name} (crashed: $it)", false) }
        main.postDelayed({ next(i + 1) }, 900)
    }

    fun start() {
        out.mkdirs()
        File(out, "report.txt").delete()
        val doc = a.documentHandle
        val at = intExtra("com.featherpdf.selftest.at", listOf(0f, 100f, 700f))          // page, x, y of a paragraph
        val sweep = intExtra("com.featherpdf.selftest.sweep", listOf(0f, 72f, 760f, 300f, 760f))
        val append = a.intent.getStringExtra(ViewerActivity.EXTRA_EDIT_APPEND) ?: "Edited on Android."

        step("open") {
            check("the document opened with ${Engine.pageCount(doc)} pages", Engine.pageCount(doc) > 0)
            check("its pages are drawn", a.documentView.settled)
            check("the title bar shows the file's name (${a.titleShown})", a.titleShown.endsWith("in.pdf"))
            shot("01-open")
        }
        // Nothing under the system bars (Android 15 draws apps under them): the title bar below the status bar, the page
        // below the title bar and the tools, and above the navigation bar; then with the tools at the bottom.
        fun bars(): Pair<Int, Int> {
            val ins = a.window.decorView.rootWindowInsets ?: return Pair(0, 0)
            return if (android.os.Build.VERSION.SDK_INT >= 30) {
                val i = ins.getInsets(android.view.WindowInsets.Type.systemBars())
                Pair(i.top, i.bottom)
            } else @Suppress("DEPRECATION") Pair(ins.systemWindowInsetTop, ins.systemWindowInsetBottom)
        }
        fun top(v: android.view.View) = IntArray(2).also { v.getLocationOnScreen(it) }[1]
        fun bottom(v: android.view.View) = top(v) + v.height
        step("clear of the system bars") {
            val (statusBar, navBar) = bars()
            val screen = a.window.decorView.height
            val title = (a.headerView as android.view.ViewGroup).getChildAt(0)
            lines.add("note status bar $statusBar, navigation bar $navBar, screen $screen; title ${top(title)}-${bottom(title)}, " +
                      "page ${top(a.documentView)}-${bottom(a.documentView)}, tools ${top(a.toolsView)}-${bottom(a.toolsView)}")
            check("the system reports its bars (status bar $statusBar px)", statusBar > 0)
            check("the title bar is below the status bar", top(title) + title.paddingTop >= statusBar && title.height > title.paddingTop)
            check("the tools are at the top, under the title bar", top(a.toolsView) >= bottom(title) && bottom(a.toolsView) <= top(a.documentView))
            check("the page starts below the title bar and the tools", top(a.documentView) >= bottom(a.headerView))
            check("the page ends above the navigation bar", bottom(a.documentView) <= screen - navBar)
            a.placeTools(false)
        }
        step("tools at the bottom") {
            val (_, navBar) = bars()
            val screen = a.window.decorView.height
            check("tools at the bottom: above the navigation bar", bottom(a.toolsView) - a.toolsView.paddingBottom <= screen - navBar && top(a.toolsView) >= bottom(a.documentView))
            check("tools at the bottom: the page still starts below the title bar", top(a.documentView) >= bottom(a.headerView))
            shot("07-tools-at-bottom")
            a.placeTools(true)
        }
        step("edit mode") {
            a.chooseTool(DocumentView.Tool.EDIT_TEXT)
            check("edit mode outlines the text", Engine.editableBlocks(doc, 0).isNotEmpty())
        }
        step("edit mode picture") { shot("02-edit-mode") }
        step("edit a paragraph") {
            var why: String? = "not run"
            a.editParagraph(at[0].toInt(), at[1], at[2]) { why = it }
            check("a paragraph is changed ($why)", why == null)
            check("the new words are in the document", Engine.find(doc, append, false, false).isNotEmpty())
        }
        step("edited picture") { shot("03-edited") }
        step("highlight") {
            val r = Engine.selectionRects(doc, sweep[0].toInt(), sweep[1], sweep[2], sweep[3], sweep[4])
            check("text is selected for a highlight", r.isNotEmpty())
            check("the highlight is added", Engine.addMarkup(doc, sweep[0].toInt(), Engine.MARKUP_HIGHLIGHT, r, 0xFFFFEB3B.toInt()))
            check("a note is added", Engine.addNote(doc, 0, 400f, 300f, "From the build check", 0xFFFFC107.toInt()))
            a.changedDocument()
        }
        // ---- as on Windows and macOS: comments with replies, resolved, filtered (kept in the file) ----
        var comments: Comments? = null
        step("comments") {
            comments = a.showComments()
            check("the Comments screen lists the note and the highlight (${comments?.shownCount})", (comments?.shownCount ?: 0) >= 2)
        }
        step("comments picture") { shot("04-comments") }
        step("comment replies and resolved") {
            val c = comments ?: return@step
            fun note() = c.threadsShown.firstOrNull { it.text == "From the build check" }
            val n = note()
            check("the note is in the list", n != null)
            if (n == null) return@step
            check("a reply is added", c.replyTo(n, "Seen on Android", -1, "Tester"))
            val n2 = note()
            check("the reply shows in its thread (${n2?.replies?.map { it.author + ": " + it.text }})", n2 != null && n2.replies.size == 1 && n2.replies[0].text == "Seen on Android")
            if (n2 != null) check("a reply to the reply", c.replyTo(n2, "Thanks", 0, "Asha"))
            note()?.let { check("marked resolved", c.resolve(it, true, "Tester")) }
            val n3 = note()
            check("resolved by the tester, two replies (${n3?.status}, ${n3?.resolvedBy}, ${n3?.replies?.size})", n3 != null && n3.resolved && n3.resolvedBy == "Tester" && n3.replies.size == 2)
            Comments.status = 2; c.refresh()
            check("filter Resolved: only the note (${c.shownCount})", c.shownCount == 1 && c.threadsShown[0].obj == n.obj)
            Comments.status = 1; c.refresh()
            check("filter Open: the note is not there (${c.shownCount})", c.shownCount >= 1 && c.threadsShown.none { it.obj == n.obj })
            Comments.status = 0; Comments.words = "android"; c.refresh()
            check("filter words found in a reply (${c.shownCount})", c.shownCount == 1)
            Comments.words = ""; Comments.author = "Asha"; c.refresh()
            check("filter by a reply's author (${c.shownCount})", c.shownCount == 1)
            Comments.author = ""; c.refresh()
            shot("04-comments-resolved")
            c.dismiss()
        }
        step("draw with touches") {
            a.chooseTool(DocumentView.Tool.DRAW)
            val v = a.documentView
            val (cx, cy) = v.pageCenterOnScreen(v.currentPage)
            val before = countInk(doc, v.currentPage)
            val t0 = SystemClock.uptimeMillis()
            fun ev(action: Int, x: Float, y: Float, t: Long) = MotionEvent.obtain(t0, t, action, x, y, 0).also { v.dispatchTouchEvent(it); it.recycle() }
            ev(MotionEvent.ACTION_DOWN, cx - 120, cy, t0)
            for (k in 1..12) ev(MotionEvent.ACTION_MOVE, cx - 120 + k * 20f, cy + if (k % 2 == 0) 30f else -30f, t0 + k * 16L)
            ev(MotionEvent.ACTION_UP, cx + 120, cy, t0 + 220)
            check("a stroke drawn with a finger becomes a drawing on the page", countInk(doc, v.currentPage) > before)
            a.chooseTool(DocumentView.Tool.READ)
        }
        step("draw with a pen, the hand resting on the screen") {
            a.chooseTool(DocumentView.Tool.DRAW)
            val v = a.documentView
            val (cx, cy) = v.pageCenterOnScreen(v.currentPage)
            val before = countInk(doc, v.currentPage)
            val t0 = SystemClock.uptimeMillis()
            val pen = MotionEvent.PointerProperties().apply { id = 0; toolType = MotionEvent.TOOL_TYPE_STYLUS }
            val hand = MotionEvent.PointerProperties().apply { id = 1; toolType = MotionEvent.TOOL_TYPE_FINGER }
            fun at(x: Float, y: Float, p: Float) = MotionEvent.PointerCoords().apply { this.x = x; this.y = y; pressure = p; size = 0.05f }
            fun send(action: Int, t: Long, vararg pts: Pair<MotionEvent.PointerProperties, MotionEvent.PointerCoords>) {
                val e = MotionEvent.obtain(t0, t, action, pts.size, pts.map { it.first }.toTypedArray(), pts.map { it.second }.toTypedArray(),
                                           0, 0, 1f, 1f, 0, 0, InputDevice.SOURCE_STYLUS or InputDevice.SOURCE_TOUCHSCREEN, 0)
                v.dispatchTouchEvent(e); e.recycle()
            }
            val y = cy + 90
            send(MotionEvent.ACTION_DOWN, t0, pen to at(cx - 120, y, 0.1f))
            for (k in 1..6) send(MotionEvent.ACTION_MOVE, t0 + k * 16L, pen to at(cx - 120 + k * 20f, y, 0.1f + k * 0.15f))
            val palm = at(cx + 40, cy + 260, 0.6f)   // the hand comes to rest below the pen
            send(MotionEvent.ACTION_POINTER_DOWN or (1 shl MotionEvent.ACTION_POINTER_INDEX_SHIFT), t0 + 110, pen to at(cx, y, 1f), hand to palm)
            for (k in 7..12) send(MotionEvent.ACTION_MOVE, t0 + k * 16L, pen to at(cx - 120 + k * 20f, y, 1f - (k - 6) * 0.13f), hand to palm)
            send(MotionEvent.ACTION_POINTER_UP or (1 shl MotionEvent.ACTION_POINTER_INDEX_SHIFT), t0 + 220, pen to at(cx + 120, y, 0.2f), hand to palm)
            send(MotionEvent.ACTION_UP, t0 + 240, pen to at(cx + 120, y, 0.2f))
            val after = countInk(doc, v.currentPage)
            check("a pen's stroke with its pressure becomes one drawing; the hand resting on the screen draws nothing ($before -> $after)", after == before + 1)
            check("the pen is known", v.stylusSeen)
            // once a pen has drawn, a finger moves the page instead
            fun ev(action: Int, x: Float, yy: Float, t: Long) = MotionEvent.obtain(t0, t, action, x, yy, 0).also { v.dispatchTouchEvent(it); it.recycle() }
            val t1 = t0 + 400
            ev(MotionEvent.ACTION_DOWN, cx - 60, cy - 40, t1)
            for (k in 1..6) ev(MotionEvent.ACTION_MOVE, cx - 60 + k * 20f, cy - 40, t1 + k * 16L)
            ev(MotionEvent.ACTION_UP, cx + 60, cy - 40, t1 + 120)
            check("a finger no longer draws once a pen has", countInk(doc, v.currentPage) == after)
            a.chooseTool(DocumentView.Tool.READ)
        }
        step("annotated picture") { shot("04-annotated") }
        step("find") {
            a.runSearch(append.split(' ').first())
            val m = a.documentView.marks
            check("finding shows the matches", m.isNotEmpty())
            val r = a.documentView.markOnScreen(0)
            check("the first match is scrolled into view", r != null && r.top >= 0 && r.bottom <= a.documentView.height && r.width() > 2)
        }
        step("found picture") { shot("05-found") }
        step("night colours") { a.documentView.colours = Engine.COLOURS_NIGHT }
        step("night picture") {
            shot("06-night")
            a.documentView.colours = Engine.COLOURS_NORMAL
        }
        step("undo and redo") {
            check("undo", Engine.undo(doc))
            check("redo", Engine.redo(doc))
            a.changedDocument()
        }
        // as on Windows and macOS: tabs, the sidebar (thumbnails and bookmarks) and a tap for full screen
        step("tabs") {
            check("one tab, shown in the tab strip", a.tabCount == 1 && a.tabStripView.visibility == android.view.View.VISIBLE && a.tabStripView.height > 0)
            a.intent.getStringExtra(ViewerActivity.EXTRA_PATH)?.let { a.openPathInTab(it) }
        }
        step("a second tab") {
            check("a second document opens in a second tab", a.tabCount == 2 && a.currentTab == 1 && a.documentHandle != doc)
            shot("10-two-tabs")
            a.switchTo(0)
            check("the first tab shows its own document again", a.currentTab == 0 && a.documentHandle == doc)
            a.closeTab(1)
            check("closing the second tab leaves the first", a.tabCount == 1 && a.documentHandle == doc)
            a.setSidebar(true)
        }
        step("sidebar") {
            check("the sidebar is shown, a row for each page", a.sidebarView.visibility == android.view.View.VISIBLE && a.thumbnailRows == Engine.pageCount(doc))
        }
        step("sidebar thumbnails") {
            check("page thumbnails are drawn (${a.thumbnailsDrawn})", a.thumbnailsDrawn > 0)
            shot("11-sidebar")
            a.setSidebar(false)
            a.setFullScreen(true)
        }
        step("full screen") {
            check("full screen: the title bar, tabs and tools are hidden", a.fullScreenNow && a.headerView.visibility == android.view.View.GONE && a.toolsView.visibility == android.view.View.GONE)
            shot("12-full-screen")
            a.setFullScreen(false)
            check("and shown again", !a.fullScreenNow && a.headerView.visibility == android.view.View.VISIBLE)
        }
        // ---- reading mode: the text reflowed to the screen, at a size of the reader's choosing ----
        step("reading mode") { a.reading.show() }
        stepWhen("reading mode read", { a.reading.loaded }) {
            val r = a.reading
            check("the pages' text reflowed (${r.blockCount} blocks)", r.loaded && r.blockCount >= 3)
            check("the edited paragraph is in it", r.itemsNow.any { it.text.contains(append) })
        }
        step("reading picture") { shot("07-reading") }
        step("larger text") {
            val was = a.reading.textSize
            a.reading.setSize(was + 6)
            check("the text made larger (${a.reading.textSize})", a.reading.textSize == was + 6)
        }
        step("larger text picture") { shot("07-reading-larger"); a.reading.setSize(a.reading.textSize - 6) }
        step("back to the pages") {
            if (a.reading.isOpen) a.onBackPressed()
            check("Back closes reading mode, the document still open", !a.reading.isOpen && !a.isFinishing)
        }
        // ---- e-invoices: one made of an ordinary invoice, opened, then read back and checked ----
        val invoice = File(File(a.intent.getStringExtra(ViewerActivity.EXTRA_PATH) ?: "").parentFile, "invoice.pdf")
        if (invoice.exists()) {
            step("e-invoice: an ordinary invoice") { a.openPathInTab(invoice.path) }
            stepWhen("e-invoice form", { a.tabCount == 2 && a.documentHandle != 0L && a.documentHandle != doc }) {
                a.einvoice.show()
                val s = a.einvoice.shown
                check("no e-invoice inside, the form offered (${s.getOrNull(5)})", s.getOrNull(0) == "0" && a.einvoice.formBox?.text?.contains("Invoice number: 2024-017") == true)
                check("the invoice's three lines read", (a.einvoice.formBox?.text?.split("\nLine: ")?.size ?: 0) == 4)
            }
            step("e-invoice form picture") { shot("08-einvoice-form") }
            step("e-invoice made") {
                val form = a.einvoice.formBox?.text?.toString() ?: ""
                a.einvoice.dialog?.dismiss()
                val f = a.einvoice.make(form, askWhere = false)
                check("made and opened in a tab", f != null && f.length() > 1000)
                f?.copyTo(File(out, "einvoice.pdf"), overwrite = true)
            }
            stepWhen("e-invoice read back", { a.tabCount == 3 && a.documentHandle != 0L }) {
                a.einvoice.show()
                val s = a.einvoice.shown
                check("an e-invoice inside, nothing wrong (${s.getOrNull(5)})", s.getOrNull(0) == "1" && s.getOrNull(1) == "1" && s.getOrNull(2) == "0")
            }
            step("e-invoice picture") { shot("08-einvoice") }
            step("e-invoice closed") {
                a.einvoice.dialog?.dismiss()
                a.closeTab(2)
                a.closeTab(1)
                a.switchTo(0)
                check("back to the first document", a.tabCount == 1 && a.documentHandle == doc)
            }
        }
        // ---- accessible PDFs (PDF/UA): the tags plan, a picture described, tagged, the report, kept ----
        val uaFile = File(File(a.intent.getStringExtra(ViewerActivity.EXTRA_PATH) ?: "").parentFile, "ua.pdf")
        if (uaFile.exists()) {
            step("pdf/ua: an untagged report") { a.openPathInTab(uaFile.path) }
            stepWhen("pdf/ua plan", { a.tabCount == 2 && a.documentHandle != 0L && a.documentHandle != doc }) {
                a.uaTags.show()
                val p = a.uaTags.plan
                check("its plan: 11 parts, a picture without a description, not PDF/UA (${p.drop(1).joinToString(" ")})",
                      p.size == 6 && p[1] == "11" && p[3] == "1" && p[5] == "0" && a.uaTags.planBox?.text?.contains("#7 Figure:\n") == true)
            }
            step("pdf/ua plan picture") { shot("09-pdfua-plan") }
            step("pdf/ua tagged") {
                val text = a.uaTags.planBox?.text?.toString() ?: ""
                a.uaTags.dialog?.dismiss()
                val r = a.uaTags.tag(text.replace("#7 Figure:\n", "#7 Figure: A bar chart: incidents fell in each quarter\n"))
                check("tagged: ${r.getOrNull(2)} parts, ${r.getOrNull(4)} picture (${r.getOrNull(5)} described); still not met: ${r.getOrNull(7)?.trim()}",
                      r.getOrNull(0) == "1" && r.getOrNull(5) == "1" && Engine.isModified(a.documentHandle))
                Engine.bytesToSave(a.documentHandle)?.let { File(out, "ua-tagged.pdf").writeBytes(it) }
                check("the report opens in a tab", a.uaTags.openReport())
            }
            stepWhen("pdf/ua report", { a.tabCount == 3 && a.documentHandle != 0L }) { shot("09-pdfua-report") }
            step("pdf/ua closed") {
                a.closeTab(2)
                a.switchTo(1)
                Engine.markSaved(a.documentHandle)
                a.closeTab(1)
                a.switchTo(0)
                check("back to the first document", a.tabCount == 1 && a.documentHandle == doc)
            }
        }
        step("save") {
            val bytes = Engine.bytesToSave(doc)
            check("the document is written", bytes != null && bytes.size > 500)
            bytes?.let { File(out, "saved.pdf").writeBytes(it); Engine.markSaved(doc) }
            check("then it is not modified", !Engine.isModified(doc))
        }
        // ---- printing: the sheets handed to Android's print window (saved here for the check to read) ----
        step("print as a booklet") {
            val b = Printing.sheets(doc, Printing.BOOKLET)
            check("a booklet's sheets are made", b != null && b.size > 500)
            b?.let { File(out, "booklet.pdf").writeBytes(it) }
        }
        step("print as a poster") {
            val p = Printing.sheets(doc, Printing.POSTER, page = 0, size = 0)
            check("a poster's sheets are made", p != null && p.size > 500)
            p?.let { File(out, "poster.pdf").writeBytes(it) }
            val pp = Printing.paper()
            val v = Engine.posterPlan(doc, 0, 2, 0f, pp[0], pp[1])
            check("two sheets wide (${v.joinToString()})", v[0] == 2 && v[1] >= 2)
        }
        step("print copy") {
            val c = Printing.sheets(doc, Printing.PLAIN)
            check("the pages as they print", c != null && c.size > 500)
            c?.let { File(out, "print.pdf").writeBytes(it) }
        }
        // ---- as on Windows and macOS: export, Blur out, sensitive information and redaction, Scan to PDF ----
        var exported = emptyList<File>()
        step("export as PowerPoint") { a.export(Engine.EXPORT_POWERPOINT, "pptx") { exported = it } }
        step("exported PowerPoint") {
            val f = exported.firstOrNull()
            check("export as PowerPoint makes a .pptx (${f?.name}, ${f?.length()} bytes)", exported.size == 1 && f != null && f.name.endsWith(".pptx") && f.length() > 3000)
            f?.copyTo(File(out, "export.pptx"), true)
            a.export(Engine.EXPORT_JPEG, "jpg") { exported = it }
        }
        step("exported pictures") {
            check("export as pictures: one JPEG for each page (${exported.map { it.name }})",
                  exported.size == Engine.pageCount(doc) && exported.all { it.name.endsWith(".jpg") && it.length() > 2000 })
        }
        step("find and blur out") {
            val areas = Engine.blurFind(doc, "new shop", false)
            check("the words to blur out are found (${areas.size / 5})", areas.size == 5)
            a.blurOut(areas, "new shop")
        }
        step("blurred words") {
            check("the blurred words are gone from the text", Engine.find(doc, "new shop", false, false).isEmpty())
            check("the rest of that line is still text", Engine.find(doc, "opened in March", false, false).isNotEmpty())
            a.chooseTool(DocumentView.Tool.BLUR)
            a.onTextSwept(sweep[0].toInt(), sweep[1], sweep[2], sweep[3], sweep[4])   // the heading, swept with the Blur tool
        }
        var headings = 0
        step("blur tool") {
            headings = Engine.find(doc, "Quarterly Report", false, false).size / 5
            check("the heading swept with the Blur tool is blurred out (${headings} left: the footer's)", headings == 1)
            val bar = Engine.objectAt(doc, 0, 110f, 500f)
            check("a tap on the chart finds the drawing (${bar?.joinToString()})", bar != null)
            if (bar != null) a.blurOut(floatArrayOf(0f, bar[1] - 0.5f, bar[2] - 0.5f, bar[3] + 0.5f, bar[4] + 0.5f), "the chart")
        }
        step("blurred picture") {
            shot("13-blurred")
            a.chooseTool(DocumentView.Tool.READ)
            check("a text box with an e-mail address and a phone number is added",
                  Engine.addTextBox(doc, 1, 72.0, 600.0, "Write to asha.rao@example.com or call +91 98450 12345.", 12.0, 0xFF000000.toInt()))
            a.changedDocument()
        }
        step("sensitive information") {
            val found = Engine.findSensitive(doc, 0)
            lines.add("note found: ${found.joinToString(" | ") { it.replace('\t', ' ') }}")
            check("the e-mail address is found", found.any { it.contains("asha.rao@example.com") })
            check("the phone number is found", found.any { it.contains("98450") })
            check("each finding is marked (${found.size})", Engine.markSensitive(doc, IntArray(found.size) { it }) == found.size)
            a.changedDocument()
            a.documentView.goToPage(1)
        }
        step("marked") {
            check("the marks are shown on the page (${a.documentView.redactions.size / 5})", a.documentView.redactions.size >= 10)
            shot("14-marked")
            a.applyRedactions(false)
        }
        step("redacted") {
            check("redacted: the e-mail address is gone", Engine.find(doc, "example.com", false, false).isEmpty())
            check("redacted: the phone number is gone", Engine.find(doc, "98450", false, false).isEmpty())
            check("and the marks are cleared", Engine.redactionMarks(doc).isEmpty() && a.documentView.redactions.isEmpty())
            shot("15-redacted")
            Engine.bytesToSave(doc)?.let { File(out, "after.pdf").writeBytes(it) }
            val image = a.intent.getStringExtra("com.featherpdf.selftest.scan")
            check("a photograph for Scan to PDF is given", image != null && File(image).exists())
            if (image != null) a.scanForTest(image, a.intent.getStringExtra("com.featherpdf.selftest.corners") ?: "")
        }
        stepWhen("scan to PDF", { a.tabCount == 2 && a.documentHandle != doc && a.documentView.settled }) {
            val scan = a.documentHandle
            val size = Engine.pageSizes(scan)
            check("the scan opens in a new tab: one page (${Engine.pageCount(scan)})", a.tabCount == 2 && scan != doc && Engine.pageCount(scan) == 1)
            check("the page is the size of A4 (${size.joinToString()})", size.size >= 2 && kotlin.math.abs(size[1] - 842f) < 12 && kotlin.math.abs(size[0] - 595f) < 40)
            check("its name says it is a scan (${a.titleShown})", a.titleShown.contains("Scan "))
            Engine.bytesToSave(scan)?.let { File(out, "scan.pdf").writeBytes(it) }
            shot("16-scan")
            a.closeTab(1)
        }
        // ---- as on Windows and macOS: a tab's Rename file, with a name made from the document ----
        val original = File(a.intent.getStringExtra(ViewerActivity.EXTRA_PATH) ?: "")
        val toRename = File(original.parentFile, "rename-me.pdf")
        stepWhen("rename a tab's file", { a.tabCount == 1 }) {
            original.copyTo(toRename, true)
            a.openPathInTab(toRename.path)
        }
        stepWhen("renamed", { a.tabCount == 2 && a.documentView.settled }) {
            val names = Engine.suggestNames(a.documentHandle)
            check("names are made from the document (${names.joinToString(" | ")})", names.isNotEmpty())
            val to = File(toRename.parentFile, (names.firstOrNull() ?: "Renamed") + ".pdf")
            to.delete()
            var problem: String? = "never answered"
            a.renameShown(names.firstOrNull() ?: "Renamed") { problem = it }
            check("the file has the name picked, the tab and title follow (${a.titleShown}; ${problem ?: "ok"})",
                problem == null && to.exists() && !toRename.exists() && a.titleShown == to.name && a.tabCount == 2)
            original.copyTo(toRename, true)
            var clash: String? = null
            a.renameShown("rename-me") { clash = it }
            check("another file of that name is never replaced (${clash ?: "renamed"})", clash?.contains("already") == true && to.exists() && toRename.exists() && a.titleShown == to.name)
            var again: String? = "never answered"
            a.renameShown(to.name.removeSuffix(".pdf")) { again = it }
            check("its own name again changes nothing", again == null && to.exists() && a.titleShown == to.name)
            a.closeTab(1)
            to.delete(); toRename.delete()
        }
        // last: Android's print window on the booklet's sheets (the check looks at it, then goes back)
        step("print window") { a.printing.print(Printing.BOOKLET) }
        stepWhen("print job", { a.printing.lastJob != null }) {
            check("the print window was opened for the booklet (${a.printing.lastJob})", a.printing.lastJob?.endsWith("(booklet)") == true)
            printing = true
        }
        main.postDelayed({ next(0) }, 600)
    }

    private var printing = false

    /** How many drawings a page has: the annotations found on a grid of points that are ink. */
    private fun countInk(doc: Long, page: Int): Int {
        val kind = arrayOfNulls<String>(2)
        val seen = HashSet<Int>()
        val size = Engine.pageSizes(doc)
        val w = size[2 * page]
        val h = size[2 * page + 1]
        var y = 0f
        while (y < h) {
            var x = 0f
            while (x < w) {
                val i = Engine.annotAt(doc, page, x, y, kind)
                if (i >= 0 && kind[0] == "drawing") seen.add(i)
                x += 10f
            }
            y += 10f
        }
        return seen.size
    }

    private fun finish() {
        lines.add(if (fails == 0) "ALL PASSED" else "SOME FAILED")
        File(out, "report.txt").writeText(lines.joinToString("\n") + "\nDONE\n")
        if (!printing) a.finish()   // (the print window stays for the check to see; it goes back itself)
    }
}
