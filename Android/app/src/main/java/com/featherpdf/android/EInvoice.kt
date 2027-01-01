package com.featherpdf.android

import android.app.AlertDialog
import android.graphics.Typeface
import android.text.InputType
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import com.featherpdf.engine.Engine
import java.io.File

/**
 * E-invoices (ZUGFeRD / Factur-X), as on Windows and macOS: the invoice inside a PDF shown in words and checked, its XML
 * saved, a report opened in a tab; or, for an ordinary PDF invoice, a Factur-X PDF/A-3 made of it from the fields read on
 * its pages, after they have been checked and corrected. Everything is done on the phone (shared/einvoice).
 */
class EInvoice(private val a: ViewerActivity) {
    private val doc get() = a.documentHandle
    private fun dp(v: Int) = (v * a.resources.displayMetrics.density).toInt()

    /** The dialog that is open (for the build check). */
    var dialog: AlertDialog? = null
        private set
    /** The form's text box while making one (for the build check). */
    var formBox: EditText? = null
        private set
    /** What show() found: {present, readable, errors, warnings, file, headline, text}. */
    var shown: Array<String> = emptyArray()
        private set

    private fun baseName(): String = a.title.toString().removePrefix("• ").substringBeforeLast('.')

    fun show() {
        if (doc == 0L) return
        val v = Engine.invoiceShow(doc)
        shown = v
        if (v.size < 7) return
        if (v[0] == "1") showInvoice(v) else offerToMake(v[5])
    }

    private fun showInvoice(v: Array<String>) {
        val body = TextView(a).apply {
            text = v[6]
            setTextIsSelectable(true)
            typeface = Typeface.MONOSPACE
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
            setPadding(dp(20), dp(8), dp(20), dp(8))
        }
        val box = LinearLayout(a).apply {
            orientation = LinearLayout.VERTICAL
            addView(TextView(a).apply { text = v[5]; setPadding(dp(20), dp(12), dp(20), 0); setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f) })
            addView(ScrollView(a).apply { addView(body) }, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))
        }
        dialog = AlertDialog.Builder(a).setTitle("E-invoice").setView(box)
            .setPositiveButton("Report") { _, _ -> openReport() }
            .setNeutralButton("Save the XML\u2026") { _, _ ->
                Engine.invoiceXml(doc)?.let { a.saveFileAs("text/xml", v[4].ifEmpty { baseName() + ".xml" }, it) }
            }
            .setNegativeButton("Close", null).show()
    }

    /** The invoice and its check as a PDF, in a tab of its own. */
    fun openReport(): Boolean {
        val pdf = Engine.invoiceReport(doc) ?: return false
        val f = File(File(a.cacheDir, "reports").apply { mkdirs() }, "E-invoice report - ${baseName()}.pdf")
        f.writeBytes(pdf)
        a.openPathInTab(f.path)
        return true
    }

    private fun offerToMake(headline: String) {
        val form = Engine.invoiceDraft(doc)
        val edit = EditText(a).apply {
            setText(form)
            typeface = Typeface.MONOSPACE
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            isSingleLine = false
            gravity = Gravity.TOP or Gravity.START
            setHorizontallyScrolling(true)
            minLines = 8
        }
        formBox = edit
        val problem = TextView(a).apply {
            setTextColor(0xFFC62828.toInt())
            setPadding(dp(20), dp(4), dp(20), 0)
            visibility = View.GONE
        }
        val box = LinearLayout(a).apply {
            orientation = LinearLayout.VERTICAL
            addView(TextView(a).apply {
                text = "$headline\n\nBelow is what was read from the pages, one item a line as \u201cName: value\u201d; each invoice line as " +
                       "\u201cLine: description | quantity | unit | price | VAT % | category\u201d. Put right what is wrong and fill in what is missing."
                setPadding(dp(20), dp(12), dp(20), dp(4))
            })
            addView(problem)
            addView(edit, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f).apply { leftMargin = dp(16); rightMargin = dp(16) })
        }
        val d = AlertDialog.Builder(a).setTitle("Make an e-invoice").setView(box)
            .setPositiveButton("Make\u2026", null).setNegativeButton("Cancel", null).create()
        d.setOnShowListener {
            d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {   // checked first: the dialog stays open while something is wrong
                val text = edit.text.toString()
                val wrong = Engine.invoiceFormProblems(text)
                if (wrong.isNotEmpty()) {
                    problem.text = "Put these right first:\n$wrong".trimEnd()
                    problem.visibility = View.VISIBLE
                    return@setOnClickListener
                }
                d.dismiss()
                make(text)
            }
        }
        dialog = d
        d.show()
    }

    /** Makes the e-invoice of the form's text, opens it in a tab and asks where to keep it. */
    fun make(form: String, askWhere: Boolean = true): File? {
        val err = arrayOfNulls<String>(1)
        val pdf = Engine.invoiceMake(doc, form, err)
        if (pdf == null) {
            AlertDialog.Builder(a).setTitle("Not made").setMessage("The e-invoice could not be made.\n\n${err[0] ?: ""}").setPositiveButton("OK", null).show()
            return null
        }
        val name = "${baseName()} (e-invoice).pdf"
        val f = File(File(a.filesDir, "e-invoices").apply { mkdirs() }, name)
        f.writeBytes(pdf)
        a.openPathInTab(f.path)
        if (askWhere) a.saveFileAs("application/pdf", name, pdf)
        Toast.makeText(a, "E-invoice made: a PDF/A-3 with its Factur-X XML inside.", Toast.LENGTH_LONG).show()
        return f
    }
}
