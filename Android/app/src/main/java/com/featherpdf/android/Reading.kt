package com.featherpdf.android

import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.Typeface
import android.os.Handler
import android.os.Looper
import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.style.StyleSpan
import android.util.LruCache
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.AbsListView
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import com.featherpdf.engine.Engine
import java.nio.ByteBuffer
import java.util.concurrent.Executors
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Reading mode: the document's text reflowed to the screen's width, at a size of the reader's choosing (headings,
 * paragraphs, lists, tables and pictures, in reading order, from exporter::readingPage). Drawn over the pages; Back or
 * Done returns to the page being read.
 */
class Reading(private val a: ViewerActivity) {
    /** One thing in the list: a page's start, or one of its blocks. */
    class Item(val page: Int, val kind: Int, val level: Int, val bold: Boolean, val text: String, val box: FloatArray)

    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadExecutor()
    private val pictures = LruCache<String, Bitmap>(24)
    private var panel: FrameLayout? = null
    private var list: ListView? = null
    private var pageLabel: TextView? = null
    private val items = ArrayList<Item>()
    private var doc = 0L
    private var generation = 0
    private var size = 18f

    val isOpen: Boolean get() = panel != null
    /** The build check: how many blocks have been read, and whether every page has. */
    val blockCount: Int get() = items.count { it.kind >= 0 }
    var loaded = false
        private set
    val itemsNow: List<Item> get() = items

    private fun dp(v: Int) = (v * a.resources.displayMetrics.density).roundToInt()
    private val night get() = a.documentView.colours == Engine.COLOURS_NIGHT || a.documentView.colours == Engine.COLOURS_BLACKBOARD ||
                              a.documentView.colours == Engine.COLOURS_BLACKBOARD_ORIGINAL
    private val ink get() = if (night) 0xFFE8E6E3.toInt() else 0xFF202124.toInt()
    private val paper get() = if (night) 0xFF121212.toInt() else 0xFFFBFAF7.toInt()

    fun show() {
        if (isOpen) return
        doc = a.documentHandle
        if (doc == 0L) return
        size = a.getSharedPreferences("reading", 0).getFloat("size", 18f)
        val gen = ++generation
        items.clear(); loaded = false
        val startPage = a.documentView.currentPage

        val bar = LinearLayout(a).apply {
            orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(8), dp(4), dp(8), dp(4)); setBackgroundColor(if (night) 0xFF1E1E1E.toInt() else 0xFFEEEDE9.toInt())
        }
        fun button(t: String, onClick: () -> Unit) = Button(a, null, android.R.attr.borderlessButtonStyle).apply {
            text = t; setTextColor(ink); isAllCaps = false; setOnClickListener { onClick() }
        }
        bar.addView(button("Done") { close() })
        pageLabel = TextView(a).apply { setTextColor(ink); gravity = Gravity.CENTER; textSize = 14f }
        bar.addView(pageLabel, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        bar.addView(button("A\u2212") { setSize(size - 2) }.apply { contentDescription = "Smaller text" })
        bar.addView(button("A+") { setSize(size + 2) }.apply { contentDescription = "Larger text" })

        val lv = ListView(a).apply {
            divider = null; setBackgroundColor(paper); isVerticalScrollBarEnabled = true; isFastScrollEnabled = true
            setPadding(dp(20), dp(8), dp(20), dp(40)); clipToPadding = false
            adapter = this@Reading.adapter
            setOnScrollListener(object : AbsListView.OnScrollListener {
                override fun onScrollStateChanged(v: AbsListView?, state: Int) {}
                override fun onScroll(v: AbsListView?, first: Int, visible: Int, total: Int) { showPage(first) }
            })
        }
        val busy = ProgressBar(a).apply { isIndeterminate = true }
        val box = LinearLayout(a).apply { orientation = LinearLayout.VERTICAL; setBackgroundColor(paper) }
        box.addView(bar, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        val middle = FrameLayout(a)
        middle.addView(lv, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
        middle.addView(busy, FrameLayout.LayoutParams(dp(48), dp(48), Gravity.CENTER))
        box.addView(middle, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))
        val p = FrameLayout(a).apply { isClickable = true; addView(box); fitsSystemWindows = true }
        a.addContentView(p, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
        panel = p; list = lv
        pageLabel?.text = "Page ${startPage + 1}"

        // the pages read one after another in the background, shown as they come; the list opens at the current page
        val d = doc
        val pages = Engine.pageCount(d)
        worker.execute {
            val body = Engine.readingBodySize(d)
            var jumped = false
            var batch = ArrayList<Item>()
            for (pg in 0 until pages) {
                if (gen != generation) return@execute
                batch.add(Item(pg, -1, 0, false, "", FloatArray(4)))
                for (row in Engine.readingPage(d, pg, body) ?: emptyArray()) {
                    val f = row.split('\u001F', limit = 8)
                    if (f.size < 8) continue
                    batch.add(Item(pg, f[0].toInt(), f[1].toInt(), f[2] == "1", f[7],
                                   floatArrayOf(f[3].toFloat(), f[4].toFloat(), f[5].toFloat(), f[6].toFloat())))
                }
                if (pg == pages - 1 || batch.size > 60 || pg == startPage) {
                    val add = batch; batch = ArrayList()
                    val last = pg == pages - 1
                    val jump = !jumped && pg >= startPage
                    if (jump) jumped = true
                    main.post {
                        if (gen != generation) return@post
                        items.addAll(add)
                        adapter.notifyDataSetChanged()
                        if (jump) { list?.setSelection(items.indexOfFirst { it.kind < 0 && it.page == startPage }.coerceAtLeast(0)); busy.visibility = View.GONE }
                        if (last) { loaded = true; busy.visibility = View.GONE }
                    }
                }
            }
        }
    }

    fun close() {
        val p = panel ?: return
        val first = list?.firstVisiblePosition ?: -1
        val page = items.getOrNull(first)?.page
        generation++
        (p.parent as? ViewGroup)?.removeView(p)
        panel = null; list = null
        pictures.evictAll()
        if (page != null) a.documentView.goToPage(page)
    }

    fun setSize(s: Float) {
        size = s.coerceIn(12f, 40f)
        a.getSharedPreferences("reading", 0).edit().putFloat("size", size).apply()
        val first = list?.firstVisiblePosition ?: 0
        adapter.notifyDataSetChanged()
        list?.setSelection(first)
    }

    val textSize: Float get() = size

    private fun showPage(first: Int) {
        val it = items.getOrNull(first) ?: return
        pageLabel?.text = "Page ${it.page + 1} of ${Engine.pageCount(doc)}"
    }

    private val adapter = object : BaseAdapter() {
        override fun getCount() = items.size
        override fun getItem(i: Int) = items[i]
        override fun getItemId(i: Int) = i.toLong()
        override fun getViewTypeCount() = 4
        override fun getItemViewType(i: Int) = when (items[i].kind) { Engine.BLOCK_FIGURE -> 1; Engine.BLOCK_TABLE -> 2; -1 -> 3; else -> 0 }

        override fun getView(i: Int, convert: View?, parent: ViewGroup): View {
            val it = items[i]
            return when (getItemViewType(i)) {
                1 -> figure(it, convert as? ImageView)
                2 -> table(it)
                3 -> (convert as? TextView ?: TextView(a)).apply {
                    text = "Page ${it.page + 1}"; setTextColor(0xFF8A8A8A.toInt()); textSize = 12f
                    setPadding(0, if (i == 0) dp(4) else dp(20), 0, dp(4)); typeface = Typeface.DEFAULT
                }
                else -> text(it, convert as? TextView)
            }
        }
    }

    private fun text(it: Item, reuse: TextView?): TextView {
        val t = reuse ?: TextView(a)
        t.setTextColor(ink)
        t.setLineSpacing(0f, 1.35f)
        t.setTextIsSelectable(false)
        when (it.kind) {
            Engine.BLOCK_HEADING -> {
                val k = when (it.level) { 1 -> 1.6f; 2 -> 1.35f; 3 -> 1.18f; else -> 1.05f }
                t.setTextSize(TypedValue.COMPLEX_UNIT_SP, size * k)
                t.typeface = Typeface.DEFAULT_BOLD
                t.text = it.text
                t.setPadding(0, dp(16), 0, dp(6))
                t.isFocusable = true
                if (android.os.Build.VERSION.SDK_INT >= 28) t.isAccessibilityHeading = true
            }
            Engine.BLOCK_BULLET -> {
                t.setTextSize(TypedValue.COMPLEX_UNIT_SP, size)
                t.typeface = Typeface.SERIF
                t.text = "\u2022  " + it.text
                t.setPadding(dp(12), dp(2), 0, dp(2))
                if (android.os.Build.VERSION.SDK_INT >= 28) t.isAccessibilityHeading = false
            }
            else -> {
                t.setTextSize(TypedValue.COMPLEX_UNIT_SP, size)
                t.typeface = Typeface.SERIF
                t.text = if (it.bold) SpannableStringBuilder(it.text).apply { setSpan(StyleSpan(Typeface.BOLD), 0, length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE) } else it.text
                t.setPadding(0, dp(6), 0, dp(6))
                if (android.os.Build.VERSION.SDK_INT >= 28) t.isAccessibilityHeading = false
            }
        }
        return t
    }

    private fun table(it: Item): View {
        val grid = LinearLayout(a).apply { orientation = LinearLayout.VERTICAL; setPadding(0, dp(8), 0, dp(8)) }
        val rows = it.text.split('\u001E').map { r -> r.split('\u001D') }
        val cols = rows.maxOfOrNull { r -> r.size } ?: 0
        rows.forEachIndexed { ri, r ->
            val line = LinearLayout(a).apply { orientation = LinearLayout.HORIZONTAL }
            for (c in 0 until cols) {
                line.addView(TextView(a).apply {
                    text = r.getOrElse(c) { "" }; setTextColor(ink); setTextSize(TypedValue.COMPLEX_UNIT_SP, size * 0.85f)
                    if (ri == 0) typeface = Typeface.DEFAULT_BOLD
                    setPadding(dp(6), dp(4), dp(12), dp(4)); minWidth = dp(72)
                    setBackgroundColor(if (ri % 2 == 0) (if (night) 0xFF1C1C1C.toInt() else 0xFFF0EEE8.toInt()) else Color.TRANSPARENT)
                })
            }
            grid.addView(line)
        }
        return HorizontalScrollView(a).apply { addView(grid); isHorizontalScrollBarEnabled = true }
    }

    /** A picture: that part of the page, drawn at the screen's width (in the background, kept for a while). */
    private fun figure(it: Item, reuse: ImageView?): ImageView {
        val v = reuse ?: ImageView(a).apply { adjustViewBounds = true; scaleType = ImageView.ScaleType.FIT_CENTER }
        val width = max(1, (list?.width ?: a.resources.displayMetrics.widthPixels) - dp(40))
        val key = "${it.page}:${it.box.joinToString()}:$width"
        v.tag = key
        v.setPadding(0, dp(8), 0, dp(8))
        v.contentDescription = "Picture on page ${it.page + 1}"
        val have = pictures.get(key)
        if (have != null) { v.setImageBitmap(have); return v }
        v.setImageDrawable(null)
        v.minimumHeight = dp(120)
        val d = doc
        worker.execute {
            val b = renderArea(d, it.page, it.box, width) ?: return@execute
            main.post { pictures.put(key, b); if (v.tag == key) v.setImageBitmap(b) }
        }
        return v
    }

    /** `box` (left, bottom, right, top in page points) of a page, `width` pixels wide. */
    private fun renderArea(d: Long, page: Int, box: FloatArray, width: Int): Bitmap? {
        val sizes = Engine.pageSizes(d) ?: return null
        if (page * 2 + 1 >= sizes.size) return null
        val pw = sizes[page * 2]
        val ph = sizes[page * 2 + 1]
        val c = Engine.pageToDevice(d, page, pw.roundToInt(), ph.roundToInt(), floatArrayOf(box[0], box[1], box[2], box[3])) ?: return null
        val x0 = min(c[0], c[2]); val x1 = max(c[0], c[2]); val y0 = min(c[1], c[3]); val y1 = max(c[1], c[3])
        if (x1 - x0 < 1 || y1 - y0 < 1) return null
        val k = width / (x1 - x0)
        val h = ((y1 - y0) * k).roundToInt().coerceIn(1, 4000)
        val buf = ByteBuffer.allocateDirect(width * h * 4)
        // (pictures keep their own colours, at night too)
        if (!Engine.render(d, page, buf, width, h, width * 4, (-x0 * k).roundToInt(), (-y0 * k).roundToInt(), (pw * k).roundToInt(), (ph * k).roundToInt(),
                           Engine.COLOURS_NORMAL)) return null
        buf.position(0)
        return runCatching { Bitmap.createBitmap(width, h, Bitmap.Config.ARGB_8888).apply { copyPixelsFromBuffer(buf) } }.getOrNull()
    }
}
