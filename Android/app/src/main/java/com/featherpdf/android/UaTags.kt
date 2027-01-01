package com.featherpdf.android

import android.app.AlertDialog
import android.graphics.Typeface
import android.text.InputType
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.TextView
import com.featherpdf.engine.Engine
import java.io.File

/**
 * Accessible PDFs (PDF/UA), as on Windows and macOS: the parts of the pages in reading order, one a line, to put in another
 * order, to say what each part is and to describe the pictures; then the document tagged after them (one undo step) and
 * the PDF/UA check opened as a report in a tab. Everything is done on the phone (shared/tagging).
 */
class UaTags(private val a: ViewerActivity) {
    private val doc get() = a.documentHandle
    private fun dp(v: Int) = (v * a.resources.displayMetrics.density).toInt()

    /** The dialog that is open (for the build check). */
    var dialog: AlertDialog? = null
        private set
    /** The plan's text box (for the build check). */
    var planBox: EditText? = null
        private set
    /** What show() found: {plan, parts, pictures, without a description, has tags, meets PDF/UA}. */
    var plan: Array<String> = emptyArray()
        private set
    /** What the last tag() gave: {"1", notes, parts, pages, pictures, described, annotations, still not met} or {"0", why}. */
    var result: Array<String> = emptyArray()
        private set

    private fun baseName(): String = a.title.toString().removePrefix("• ").substringBeforeLast('.')
    private fun counted(n: Int, one: String, many: String) = "$n ${if (n == 1) one else many}"

    fun show() {
        if (doc == 0L) return
        val p = Engine.uaPlan(doc)
        plan = p
        if (p.size < 6) return
        if (p[1] == "0") { message("Nothing to tag", "These pages hold no text or pictures to tag. A scanned page needs its text recognised first."); return }
        val pictures = p[2].toInt(); val undescribed = p[3].toInt()
        val intro = (if (p[5] == "1") "This file meets PDF/UA already. " else "This file does not meet PDF/UA yet. ") +
            (if (p[4] == "1") "It has tags; the plan below follows them where they match the pages, and tagging replaces them. " else "It has no tags. ") +
            "Screen readers read the parts below in this order, one a line. Move a line to change the order; take a line out for something " +
            "not to be read. The word before the colon says what the part is (${Engine.uaKinds()}). A picture's description goes after \u201cFigure:\u201d." +
            (if (pictures > 0) "\n\n" + counted(pictures, "picture", "pictures") + ", " +
                (if (undescribed > 0) counted(undescribed, "without a description", "without descriptions") else "all described") + "." else "")
        val edit = EditText(a).apply {
            setText(p[0])
            typeface = Typeface.MONOSPACE
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE or InputType.TYPE_TEXT_FLAG_CAP_SENTENCES
            isSingleLine = false
            gravity = Gravity.TOP or Gravity.START
            setHorizontallyScrolling(true)
            minLines = 8
        }
        planBox = edit
        val problem = TextView(a).apply {
            setTextColor(0xFFC62828.toInt())
            setPadding(dp(20), dp(4), dp(20), 0)
            visibility = View.GONE
        }
        val box = LinearLayout(a).apply {
            orientation = LinearLayout.VERTICAL
            addView(TextView(a).apply { text = intro; setPadding(dp(20), dp(12), dp(20), dp(4)) })
            addView(problem)
            addView(edit, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f).apply { leftMargin = dp(16); rightMargin = dp(16) })
        }
        val d = AlertDialog.Builder(a).setTitle("Tags for accessibility (PDF/UA)").setView(box)
            .setPositiveButton("Tag", null).setNegativeButton("Cancel", null).create()
        d.setOnShowListener {
            d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {   // a line that cannot be read keeps the dialog open
                val r = tag(edit.text.toString())
                if (r.getOrNull(0) != "1") {
                    problem.text = r.getOrNull(1) ?: "The document could not be tagged."
                    problem.visibility = View.VISIBLE
                    return@setOnClickListener
                }
                d.dismiss()
                openReport()
                val parts = r[2].toInt(); val figures = r[4].toInt()
                var msg = "Tagged: " + counted(parts, "part", "parts") + " on " + counted(r[3].toInt(), "page", "pages") +
                    (if (figures > 0) ", " + counted(figures, "picture", "pictures") + " (${r[5]} described)" else "") + ".\n" +
                    r[1].lines().filter { it.isNotBlank() }.joinToString("") { "\u2022 $it\n" }
                msg += if (r[7].isBlank()) "\nThe file now meets PDF/UA (what only a person can judge aside: listen to it once with TalkBack)."
                       else "\nStill not met for PDF/UA:\n" + r[7].lines().filter { it.isNotBlank() }.joinToString("\n") { "\u2022 $it" }
                message("Tags for accessibility", "$msg\n\nSave the document to keep the tags.")
            }
        }
        dialog = d
        d.show()
    }

    /** Tags the document after the plan's text; the pages are drawn again. */
    fun tag(planText: String): Array<String> {
        val r = Engine.uaTag(doc, planText)
        result = r
        if (r.getOrNull(0) == "1") a.changedDocument()
        return r
    }

    /** The PDF/UA check as a PDF, in a tab of its own. */
    fun openReport(): Boolean {
        val pdf = Engine.uaReport(doc) ?: return false
        val f = File(File(a.cacheDir, "reports").apply { mkdirs() }, "PDF-UA report - ${baseName()}.pdf")
        f.writeBytes(pdf)
        a.openPathInTab(f.path)
        return true
    }

    private fun message(title: String, text: String) {
        dialog = AlertDialog.Builder(a).setTitle(title).setMessage(text).setPositiveButton("OK", null).show()
    }
}
