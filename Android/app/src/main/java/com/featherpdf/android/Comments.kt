package com.featherpdf.android

import android.app.AlertDialog
import android.content.Context
import android.graphics.Typeface
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.BaseAdapter
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ScrollView
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import com.featherpdf.engine.Engine

/**
 * Comments and review, as the desktop apps' Comments window: every comment with its replies, filtered by status, author,
 * kind, page or words. Tap a comment to reply (to it or to a reply), mark it resolved or reopen it, give it a review
 * status, delete a reply, or go to its page. Each change is made in the document at once (Undo takes it back) and is
 * kept in the file when the document is saved: replies and statuses as the PDF standard has them, so other readers
 * show them too.
 */
class Comments(private val a: ViewerActivity) {
    class Reply(val obj: Int, val author: String, val date: String, val text: String)
    class Thread(val obj: Int, val page: Int, val kind: String, val author: String, val date: String, val text: String, val quoted: String,
                 val status: String, val state: Int, val stateBy: String, val resolved: Boolean, val resolvedBy: String, val replies: List<Reply>)

    companion object {
        // the filter, kept while the app runs (as the screen was left)
        var status = 0
        var author = ""
        var kind = ""
        var page = -1
        var words = ""
        val STATUS_NAMES = arrayOf("All", "Open", "Resolved", "Accepted", "Rejected", "Cancelled", "Completed", "No review status")
        private val STATE_NAMES = arrayOf("Accepted", "Rejected", "Completed", "Cancelled", "Clear the review status")
        private val STATE_VALUES = intArrayOf(1, 2, 4, 3, 0)

        /** The comments the filter lets through; authors, kinds and the number of comments in all come back in `info`. */
        fun load(doc: Long, info: Array<List<String>>? = null, total: IntArray? = null): List<Thread> {
            val rows = Engine.comments(doc, status, author, kind, page, words)
            if (rows.size < 3) return emptyList()
            info?.let { it[0] = fields(rows[0]); it[1] = fields(rows[1]) }
            total?.set(0, rows[2].toIntOrNull() ?: 0)
            return (3 until rows.size).mapNotNull { parse(rows[it]) }
        }

        private fun fields(s: String): List<String> = if (s.isEmpty()) emptyList() else s.split('\u001F').dropLast(1)

        private fun parse(s: String): Thread? {
            val f = fields(s)
            if (f.size < 13) return null
            val n = f[12].toIntOrNull() ?: 0
            val replies = (0 until n).mapNotNull { k ->
                val b = 13 + k * 4
                if (b + 3 < f.size) Reply(f[b].toIntOrNull() ?: -1, f[b + 1], f[b + 2], f[b + 3]) else null
            }
            return Thread(f[0].toIntOrNull() ?: -1, f[1].toIntOrNull() ?: 0, f[2], f[3], f[4], f[5], f[6], f[7], f[8].toIntOrNull() ?: 0, f[9],
                          f[10] == "1", f[11], replies)
        }

        fun reviewer(c: Context): String =
            c.getSharedPreferences("feather", Context.MODE_PRIVATE).getString("reviewer", null) ?: (android.os.Build.MODEL ?: "Reviewer")

        fun setReviewer(c: Context, name: String) {
            if (name.isNotBlank()) c.getSharedPreferences("feather", Context.MODE_PRIVATE).edit().putString("reviewer", name.trim()).apply()
        }

        fun threadText(t: Thread): String {
            val b = StringBuilder()
            b.append(t.kind).append(if (t.author.isEmpty()) "" else " by ${t.author}").append(if (t.date.isEmpty()) "" else ", ${t.date}")
             .append(" — page ").append(t.page + 1).append('\n')
            if (t.quoted.isNotEmpty()) b.append('“').append(t.quoted).append("”\n")
            if (t.text.isNotEmpty()) b.append(t.text).append('\n')
            for (r in t.replies) b.append("\n    ").append(r.author.ifEmpty { "Reply" }).append(if (r.date.isEmpty()) "" else " (${r.date})").append(": ").append(r.text)
            if (t.replies.isNotEmpty()) b.append('\n')
            b.append('\n')
            if (t.state != 0) b.append("Review status: ").append(stateName(t.state)).append(if (t.stateBy.isEmpty()) "" else ", set by ${t.stateBy}").append('\n')
            b.append(if (t.resolved) "Resolved" + (if (t.resolvedBy.isEmpty()) "" else " by ${t.resolvedBy}") else "Open (not resolved)")
            return b.toString()
        }

        private fun stateName(s: Int) = when (s) { 1 -> "Accepted"; 2 -> "Rejected"; 3 -> "Cancelled"; 4 -> "Completed"; else -> "None" }
    }

    private fun dp(v: Int) = (v * a.resources.displayMetrics.density).toInt()
    private val doc get() = a.documentHandle
    private var shown: List<Thread> = emptyList()
    private var authors: List<String> = emptyList()
    private var kinds: List<String> = emptyList()
    private var total = 0
    private var dialog: AlertDialog? = null
    private lateinit var list: ListView
    private lateinit var count: TextView
    private lateinit var authorBox: Spinner
    private lateinit var kindBox: Spinner
    private var filling = false

    /** The comments screen. False when the document has none. */
    fun show(): Boolean {
        val info = arrayOf<List<String>>(emptyList(), emptyList())
        val t = IntArray(1)
        load(doc, info, t)
        if (t[0] == 0) {
            AlertDialog.Builder(a).setTitle("Comments").setMessage("This document has no comments yet. Add a note or a highlight first.").setPositiveButton("OK", null).show()
            return false
        }
        val box = LinearLayout(a).apply { orientation = LinearLayout.VERTICAL; setPadding(dp(16), dp(8), dp(16), 0) }
        fun spinner(items: List<String>, sel: Int, picked: (Int) -> Unit) = Spinner(a).apply {
            adapter = ArrayAdapter(a, android.R.layout.simple_spinner_dropdown_item, items)
            setSelection(sel.coerceIn(0, (items.size - 1).coerceAtLeast(0)))
            onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
                override fun onItemSelected(p: AdapterView<*>?, v: View?, i: Int, id: Long) { if (!filling) { picked(i); refresh() } }
                override fun onNothingSelected(p: AdapterView<*>?) {}
            }
        }
        val row1 = LinearLayout(a).apply { orientation = LinearLayout.HORIZONTAL }
        row1.addView(spinner(STATUS_NAMES.toList(), status) { status = it }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        authorBox = spinner(listOf("Everyone"), 0) { author = if (it > 0) authors.getOrElse(it - 1) { "" } else "" }
        row1.addView(authorBox, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        box.addView(row1)
        val row2 = LinearLayout(a).apply { orientation = LinearLayout.HORIZONTAL }
        kindBox = spinner(listOf("Every kind"), 0) { kind = if (it > 0) kinds.getOrElse(it - 1) { "" } else "" }
        row2.addView(kindBox, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        val find = EditText(a).apply {
            hint = "Find words"; setSingleLine(); setText(words)
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, st: Int, c: Int, af: Int) {}
                override fun onTextChanged(s: CharSequence?, st: Int, b: Int, c: Int) {}
                override fun afterTextChanged(e: Editable?) { words = e?.toString() ?: ""; refresh() }
            })
        }
        row2.addView(find, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        box.addView(row2)
        count = TextView(a).apply { setPadding(0, dp(4), 0, dp(4)) }
        box.addView(count)
        list = ListView(a)
        list.adapter = object : BaseAdapter() {
            override fun getCount() = shown.size
            override fun getItem(i: Int) = shown[i]
            override fun getItemId(i: Int) = i.toLong()
            override fun getView(i: Int, old: View?, parent: ViewGroup?): View {
                val t = shown[i]
                val v = (old as? LinearLayout) ?: LinearLayout(a).apply {
                    orientation = LinearLayout.VERTICAL; setPadding(dp(4), dp(8), dp(4), dp(8))
                    addView(TextView(a).apply { setTypeface(typeface, Typeface.BOLD) })
                    addView(TextView(a).apply { maxLines = 2 })
                }
                (v.getChildAt(0) as TextView).text = "Page ${t.page + 1} · ${t.kind}${if (t.author.isEmpty()) "" else " · ${t.author}"} · ${t.status}" +
                    if (t.replies.isEmpty()) "" else " · ${t.replies.size} repl${if (t.replies.size == 1) "y" else "ies"}"
                (v.getChildAt(1) as TextView).text = t.text.ifEmpty { t.quoted }.replace('\n', ' ')
                return v
            }
        }
        list.setOnItemClickListener { _, _, i, _ -> shown.getOrNull(i)?.let { showThread(it) } }
        box.addView(list, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (a.resources.displayMetrics.heightPixels * 0.45).toInt()))
        dialog = AlertDialog.Builder(a).setTitle("Comments").setView(box)
            .setPositiveButton("Close", null)
            .setNeutralButton("Summary") { _, _ -> openSummary() }
            .show()
        refresh()
        return true
    }

    /** The list again (after a change, or the filter changed); the author and kind lists follow the comments there are. */
    fun refresh() {
        val info = arrayOf<List<String>>(emptyList(), emptyList())
        val t = IntArray(1)
        shown = load(doc, info, t)
        total = t[0]
        if (info[0] != authors || info[1] != kinds) {
            authors = info[0]; kinds = info[1]
            filling = true
            var reset = false
            if (author.isNotEmpty() && authors.none { it.equals(author, true) }) { author = ""; reset = true }
            if (kind.isNotEmpty() && kind !in kinds) { kind = ""; reset = true }
            authorBox.adapter = ArrayAdapter(a, android.R.layout.simple_spinner_dropdown_item, listOf("Everyone") + authors)
            authorBox.setSelection(authors.indexOfFirst { it.equals(author, true) } + 1)
            kindBox.adapter = ArrayAdapter(a, android.R.layout.simple_spinner_dropdown_item, listOf("Every kind") + kinds)
            kindBox.setSelection(kinds.indexOf(kind) + 1)
            filling = false
            if (reset) shown = load(doc)
        }
        count.text = "${shown.size} of $total comment${if (total == 1) "" else "s"}"
        (list.adapter as BaseAdapter).notifyDataSetChanged()
    }

    val shownCount get() = shown.size
    fun dismiss() { dialog?.dismiss() }

    private fun changed(ok: Boolean) {
        if (!ok) { Toast.makeText(a, "That could not be saved in this document.", Toast.LENGTH_LONG).show(); return }
        a.changedDocument()
        refresh()
    }

    /** The build check: the same changes as a person makes them. */
    fun replyTo(t: Thread, text: String, toReply: Int = -1, who: String = reviewer(a)) =
        Engine.commentReply(doc, if (toReply >= 0) t.replies[toReply].obj else t.obj, who, text).also { changed(it) }
    fun resolve(t: Thread, resolved: Boolean, who: String = reviewer(a)) = Engine.commentResolve(doc, t.obj, resolved, who).also { changed(it) }
    fun setState(t: Thread, state: Int, who: String = reviewer(a)) = Engine.commentState(doc, t.obj, state, who).also { changed(it) }
    fun removeReply(r: Reply) = Engine.commentRemoveReply(doc, r.obj).also { changed(it) }
    val threadsShown: List<Thread> get() = shown

    /** A comment as it is now (after changes), whatever the filter lets through. */
    private fun current(obj: Int): Thread? {
        val keep = listOf(status, author, kind, page, words)
        status = 0; author = ""; kind = ""; page = -1; words = ""
        val t = load(doc).firstOrNull { it.obj == obj }
        status = keep[0] as Int; author = keep[1] as String; kind = keep[2] as String; page = keep[3] as Int; words = keep[4] as String
        return t
    }

    /** One comment: its replies, and what can be done with it. */
    private fun showThread(t0: Thread) {
        val t = current(t0.obj) ?: t0
        val body = LinearLayout(a).apply { orientation = LinearLayout.VERTICAL; setPadding(dp(20), dp(8), dp(20), 0) }
        body.addView(TextView(a).apply { text = threadText(t); setTextIsSelectable(true) })
        val to = Spinner(a).apply {
            adapter = ArrayAdapter(a, android.R.layout.simple_spinner_dropdown_item,
                listOf("Reply to the comment") + t.replies.map { "Reply to ${it.author.ifEmpty { "a reply" }}: ${it.text.take(30)}" })
        }
        if (t.replies.isNotEmpty()) body.addView(to)
        val reply = EditText(a).apply { hint = "Your reply"; inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE or InputType.TYPE_TEXT_FLAG_CAP_SENTENCES }
        body.addView(reply)
        val name = EditText(a).apply { hint = "Your name"; setSingleLine(); setText(reviewer(a)) }
        body.addView(name)
        val actions = LinearLayout(a).apply { orientation = LinearLayout.VERTICAL; setPadding(0, dp(8), 0, 0) }
        var d: AlertDialog? = null
        fun who() = name.text.toString().trim().ifEmpty { reviewer(a) }.also { setReviewer(a, it) }
        fun action(label: String, run: () -> Unit) = actions.addView(TextView(a).apply {
            text = label; setPadding(0, dp(10), 0, dp(10)); setTextColor(0xFF1F6FEB.toInt()); textSize = 16f
            setOnClickListener { run() }
        })
        action(if (t.resolved) "Reopen" else "Mark resolved") { resolve(t, !t.resolved, who()); d?.dismiss() }
        action("Review status…") {
            AlertDialog.Builder(a).setTitle("Review status").setItems(STATE_NAMES) { _, i -> setState(t, STATE_VALUES[i], who()); d?.dismiss() }.show()
        }
        if (t.replies.isNotEmpty()) action("Delete a reply…") {
            AlertDialog.Builder(a).setTitle("Delete a reply").setItems(t.replies.map { "${it.author.ifEmpty { "Reply" }}: ${it.text.take(60)}" }.toTypedArray()) { _, i ->
                AlertDialog.Builder(a).setTitle("Delete this reply?").setMessage(t.replies[i].text.take(200) + "\n\nReplies to it are deleted too.")
                    .setPositiveButton("Delete") { _, _ -> removeReply(t.replies[i]); d?.dismiss() }.setNegativeButton("Cancel", null).show()
            }.show()
        }
        action("Go to page ${t.page + 1}") { a.documentView.goToPage(t.page); d?.dismiss(); dialog?.dismiss() }
        body.addView(actions)
        d = AlertDialog.Builder(a).setTitle("${t.kind}, page ${t.page + 1}").setView(ScrollView(a).apply { addView(body) })
            .setPositiveButton("Reply", null).setNegativeButton("Close", null).show()
        d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
            val text = reply.text.toString().trim()
            if (text.isEmpty()) { reply.requestFocus(); return@setOnClickListener }
            val which = if (t.replies.isEmpty()) -1 else to.selectedItemPosition - 1
            if (replyTo(t, text, which, who())) d.dismiss()
        }
    }

    private fun openSummary() {
        val md = Engine.commentSummary(doc, status, author, kind, page, words)
        AlertDialog.Builder(a).setTitle("Review summary").setView(ScrollView(a).apply {
            addView(TextView(a).apply { text = md; setTextIsSelectable(true); setPadding(dp(20), dp(8), dp(20), dp(8)) })
        }).setPositiveButton("Close", null).setNeutralButton("Share") { _, _ -> a.shareText("Review summary", md) }.show()
    }
}
