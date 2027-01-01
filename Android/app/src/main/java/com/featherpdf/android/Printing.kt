package com.featherpdf.android

import android.app.AlertDialog
import android.content.Context
import android.os.Bundle
import android.os.CancellationSignal
import android.os.ParcelFileDescriptor
import android.print.PageRange
import android.print.PrintAttributes
import android.print.PrintDocumentAdapter
import android.print.PrintDocumentInfo
import android.print.PrintManager
import android.widget.ArrayAdapter
import android.widget.LinearLayout
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import com.featherpdf.engine.Engine
import java.io.FileOutputStream
import java.util.Locale

/**
 * Print, Print as a booklet, Print as a poster, as on Windows and macOS: the sheets are made by the engine
 * (shared/impose) and handed to Android's print window, which prints them or saves them as a PDF.
 */
class Printing(private val a: ViewerActivity) {
    companion object {
        const val PLAIN = 0
        const val BOOKLET = 1
        const val POSTER = 2
        val POSTER_SIZES = arrayOf("2 sheets wide", "3 sheets wide", "4 sheets wide", "5 sheets wide",
                                   "Twice the size (200 %)", "Three times (300 %)", "Four times (400 %)")

        /** A poster size's choice as the engine takes it: sheets across, or a scale. */
        fun posterArgs(size: Int): Pair<Int, Float> = if (size <= 3) Pair(size + 2, 0f) else Pair(0, (size - 2).toFloat())

        /** The paper most used here (points). */
        fun paper(): FloatArray = Engine.localPaper(Locale.getDefault().country)

        /** The sheets to print: the pages as they print, a booklet's sheets or a poster's. */
        fun sheets(doc: Long, kind: Int, binding: Int = 0, page: Int = 0, size: Int = 0): ByteArray? {
            val p = paper()
            return when (kind) {
                BOOKLET -> Engine.booklet(doc, binding, p[0], p[1], false)
                POSTER -> { val (across, scale) = posterArgs(size); Engine.poster(doc, page, across, scale, p[0], p[1]) }
                else -> Engine.printCopy(doc)
            }
        }
    }

    private val doc get() = a.documentHandle

    /** The three ways to print. */
    fun show() {
        if (doc == 0L) return
        AlertDialog.Builder(a).setTitle("Print")
            .setItems(arrayOf("Print\u2026", "Print as a booklet\u2026", "Print as a poster\u2026")) { _, i ->
                when (i) { 0 -> print(PLAIN); 1 -> askBooklet(); else -> askPoster() }
            }
            .setNegativeButton("Cancel", null).show()
    }

    private fun askBooklet() {
        val n = Engine.pageCount(doc)
        AlertDialog.Builder(a).setTitle("Print as a booklet")
            .setMessage("All $n pages, two on each side of a sheet turned sideways. Print on both sides, flipping on the short edge, " +
                        "then fold the stack in the middle." + (if (n % 4 != 0) " Blank pages are added at the end." else ""))
            .setPositiveButton("Binding on the left") { _, _ -> print(BOOKLET, binding = 0) }
            .setNeutralButton("On the right") { _, _ -> print(BOOKLET, binding = 1) }
            .setNegativeButton("Cancel", null).show()
    }

    private fun askPoster() {
        val page = a.documentView.currentPage
        val p = paper()
        val box = LinearLayout(a).apply { orientation = LinearLayout.VERTICAL; val d = (20 * resources.displayMetrics.density).toInt(); setPadding(d, d / 2, d, 0) }
        val spinner = Spinner(a).apply { adapter = ArrayAdapter(a, android.R.layout.simple_spinner_dropdown_item, POSTER_SIZES) }
        val info = TextView(a)
        fun plan() {
            val (across, scale) = posterArgs(spinner.selectedItemPosition)
            val v = Engine.posterPlan(doc, page, across, scale, p[0], p[1])
            info.text = "Page ${page + 1} on ${v[0]} \u00D7 ${v[1]} sheets (${v[0] * v[1]} in all), ${v[3] / 10} \u00D7 ${v[4] / 10} cm. " +
                        "Each sheet has a margin to trim, a strip that overlaps the next one, and cut marks."
        }
        spinner.onItemSelectedListener = object : android.widget.AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: android.widget.AdapterView<*>?, view: android.view.View?, pos: Int, id: Long) = plan()
            override fun onNothingSelected(parent: android.widget.AdapterView<*>?) {}
        }
        box.addView(spinner); box.addView(info)
        plan()
        AlertDialog.Builder(a).setTitle("Print as a poster").setView(box)
            .setPositiveButton("Print") { _, _ -> print(POSTER, page = page, size = spinner.selectedItemPosition) }
            .setNegativeButton("Cancel", null).show()
    }

    /** Makes the sheets (away from the screen's thread) and opens the print window on them. */
    fun print(kind: Int, binding: Int = 0, page: Int = 0, size: Int = 0) {
        val d = doc
        if (d == 0L) return
        Thread {
            val bytes = sheets(d, kind, binding, page, size)
            var landscape = false
            var count = PrintDocumentInfo.PAGE_COUNT_UNKNOWN
            when (kind) {
                BOOKLET -> { landscape = true; count = ((Engine.pageCount(d) + 3) / 4) * 2 }
                POSTER -> { val (across, scale) = posterArgs(size); val p = paper(); val v = Engine.posterPlan(d, page, across, scale, p[0], p[1]); landscape = v[2] == 1; count = v[0] * v[1] }
                else -> count = Engine.pageCount(d)
            }
            a.runOnUiThread {
                if (bytes == null) { Toast.makeText(a, "The sheets could not be made.", Toast.LENGTH_LONG).show(); return@runOnUiThread }
                val name = a.title?.toString()?.removePrefix("\u2022 ")?.removeSuffix(".pdf") ?: "Feather PDF"
                val job = name + when (kind) { BOOKLET -> " (booklet)"; POSTER -> " (poster)"; else -> "" }
                val p = paper()
                val media = if (p[0] < 600f) PrintAttributes.MediaSize.ISO_A4 else PrintAttributes.MediaSize.NA_LETTER
                val attrs = PrintAttributes.Builder().setMediaSize(if (landscape) media.asLandscape() else media.asPortrait())
                if (kind == BOOKLET) attrs.setDuplexMode(PrintAttributes.DUPLEX_MODE_SHORT_EDGE)
                lastJob = job
                (a.getSystemService(Context.PRINT_SERVICE) as PrintManager).print(job, BytesAdapter(bytes, job, count), attrs.build())
            }
        }.start()
    }

    /** The build check: the last job's name. */
    var lastJob: String? = null
        private set

    private class BytesAdapter(private val bytes: ByteArray, private val name: String, private val pages: Int) : PrintDocumentAdapter() {
        override fun onLayout(old: PrintAttributes?, new: PrintAttributes, cancel: CancellationSignal?, cb: PrintDocumentAdapter.LayoutResultCallback, extras: Bundle?) {
            if (cancel?.isCanceled == true) { cb.onLayoutCancelled(); return }
            val info = PrintDocumentInfo.Builder("$name.pdf").setContentType(PrintDocumentInfo.CONTENT_TYPE_DOCUMENT).setPageCount(pages).build()
            cb.onLayoutFinished(info, old == null)
        }
        override fun onWrite(pages: Array<out PageRange>, dest: ParcelFileDescriptor, cancel: CancellationSignal?, cb: PrintDocumentAdapter.WriteResultCallback) {
            try {
                FileOutputStream(dest.fileDescriptor).use { it.write(bytes) }
                cb.onWriteFinished(arrayOf(PageRange.ALL_PAGES))
            } catch (e: Exception) {
                cb.onWriteFailed(e.message)
            }
        }
    }
}
