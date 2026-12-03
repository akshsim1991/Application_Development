package com.featherpdf.android

import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.media.ExifInterface
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.MediaStore
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import com.featherpdf.engine.Engine
import java.io.File
import java.io.FileOutputStream
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Scan to PDF with the camera. Each page is photographed with the phone's camera app; then its four corners are put on
 * the paper's corners (they start a little inside the photo: drag each one) and the page is straightened, as a scanner
 * would have taken it. The pages become a new PDF, each the size of A4 paper, kept in the app's Scans folder and opened.
 * Nothing leaves the phone. Returns the new file's path (EXTRA_RESULT).
 *
 * For the build check (SelfTest): EXTRA_TEST_IMAGE is a picture used in place of the camera's, its corners given by
 * EXTRA_TEST_CORNERS ("x y" four times, in its pixels); the page is used and the PDF made at once.
 */
class ScanActivity : Activity() {
    private val pages = ArrayList<File>()
    private lateinit var crop: CropView
    private lateinit var status: TextView
    private lateinit var strip: LinearLayout
    private lateinit var take: Button
    private lateinit var use: Button
    private lateinit var make: Button
    private var shot: File? = null
    private val io = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    override fun onCreate(savedInstanceState: Bundle?) {
        Settings.applyTheme(this)
        super.onCreate(savedInstanceState)
        val root = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL; setBackgroundColor(Chrome.backColour(this@ScanActivity)) }
        val bar = Chrome.toolbar(this, "Scan to PDF")
        root.addView(bar)
        status = TextView(this).apply { setPadding(dp(16), dp(8), dp(16), dp(8)); textSize = 15f; setTextColor(Chrome.textColour(this@ScanActivity)) }
        root.addView(status)
        crop = CropView(this)
        root.addView(crop, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))
        strip = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; setPadding(dp(8), dp(4), dp(8), dp(4)) }
        root.addView(HorizontalScrollView(this).apply { addView(strip) }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(96)))
        val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.END; setPadding(dp(8), dp(4), dp(8), dp(8)) }
        fun button(label: String, act: () -> Unit) = Button(this, null, android.R.attr.borderlessButtonStyle).apply {
            text = label; isAllCaps = false; setOnClickListener { act() }
        }
        val cancel = button("Cancel") { leave() }
        take = button("Take a page") { takePhoto() }
        use = button("Use this page") { usePage() }
        make = button("Make PDF") { makePdf() }
        for (b in listOf(cancel, take, use, make)) row.addView(b)
        root.addView(row)
        setContentView(root)
        Chrome.fitSystemBars(this, root, bar, row)
        update()
        val test = intent.getStringExtra(EXTRA_TEST_IMAGE)
        if (test != null) {   // the build check: this picture as the camera's, used, and the PDF made
            showPhoto(File(test))
            intent.getStringExtra(EXTRA_TEST_CORNERS)?.split(' ')?.mapNotNull { it.toFloatOrNull() }?.takeIf { it.size == 8 }?.let { crop.corners = it.toFloatArray() }
            main.postDelayed({ usePage(); main.postDelayed({ makePdf() }, 600) }, 800)
        } else if (savedInstanceState == null) takePhoto()
    }

    private fun update() {
        val n = pages.size
        val cropping = crop.hasPhoto
        status.text = when {
            cropping -> "Drag each round mark onto a corner of the paper, then Use this page."
            n == 0 -> "Take a photograph of the first page, flat and well lit."
            else -> "$n page${if (n == 1) "" else "s"}. Take the next page, or Make PDF."
        }
        use.isEnabled = cropping
        make.isEnabled = n > 0 && !cropping
        take.isEnabled = !cropping
    }

    private fun takePhoto() {
        val dir = File(cacheDir, "camera").apply { mkdirs(); listFiles()?.forEach { it.delete() } }
        val name = "page-${System.currentTimeMillis()}.jpg"
        val f = File(dir, name)
        shot = f
        val u = Uri.parse("content://${ShareProvider.AUTHORITY}/camera/$name")
        val i = Intent(MediaStore.ACTION_IMAGE_CAPTURE).putExtra(MediaStore.EXTRA_OUTPUT, u)
            .addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION or Intent.FLAG_GRANT_READ_URI_PERMISSION)
        i.clipData = ClipData.newRawUri(name, u)
        try {
            startActivityForResult(i, REQ_CAMERA)
        } catch (e: ActivityNotFoundException) {
            AlertDialog.Builder(this).setTitle("Scan to PDF").setMessage("This phone has no camera app to take the pages with.")
                .setPositiveButton("OK") { _, _ -> if (pages.isEmpty()) leave() }.show()
        }
    }

    @Deprecated("Results of the platform")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION") super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != REQ_CAMERA) return
        val f = shot
        if (resultCode == RESULT_OK && f != null && f.length() > 0) showPhoto(f)
        else if (pages.isEmpty()) leave()
    }

    private fun showPhoto(f: File) {
        val b = loadUpright(f, 2400) ?: run {
            AlertDialog.Builder(this).setTitle("Scan to PDF").setMessage("The photograph could not be read.").setPositiveButton("OK", null).show()
            return
        }
        crop.setPhoto(b)
        update()
    }

    private fun usePage() {
        val b = crop.straightened() ?: return
        val dir = File(cacheDir, "scan-pages").apply { mkdirs() }
        if (pages.isEmpty()) dir.listFiles()?.forEach { it.delete() }
        val f = File(dir, "page-${pages.size + 1}.jpg")
        FileOutputStream(f).use { b.compress(Bitmap.CompressFormat.JPEG, 88, it) }
        pages.add(f)
        strip.addView(ImageView(this).apply {
            setImageBitmap(Bitmap.createScaledBitmap(b, max(1, b.width * dp(80) / max(1, b.height)), dp(80), true))
            setPadding(dp(4), 0, dp(4), 0)
        })
        b.recycle()
        crop.clear()
        update()
    }

    private fun makePdf() {
        if (pages.isEmpty()) return
        make.isEnabled = false
        status.text = "Making the PDF…"
        val files = pages.map { it.path }.toTypedArray()
        // each page the size of A4: its long side 11.69 inches
        val dpi = pages.map { f ->
            val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeFile(f.path, o)
            max(o.outWidth, o.outHeight) / 11.69f
        }.toFloatArray()
        val dir = File(getExternalFilesDir(null) ?: filesDir, "Scans").apply { mkdirs() }
        var out = File(dir, "Scan " + SimpleDateFormat("yyyy-MM-dd HH.mm", Locale.US).format(Date()) + ".pdf")
        var k = 2
        while (out.exists()) out = File(dir, out.nameWithoutExtension.substringBefore(" (") + " (${k++}).pdf")
        val target = out
        io.execute {
            val made = IntArray(1)
            val why = Engine.scansToPdf(files, dpi, target.path, made)
            main.post {
                if (why != null) {
                    AlertDialog.Builder(this).setTitle("Scan to PDF").setMessage(why).setPositiveButton("OK", null).show()
                    update()
                    return@post
                }
                setResult(RESULT_OK, Intent().putExtra(EXTRA_RESULT, target.path))
                finish()
            }
        }
    }

    private fun leave() {
        setResult(RESULT_CANCELED)
        finish()
    }

    override fun onDestroy() {
        super.onDestroy()
        io.shutdown()
    }

    companion object {
        const val EXTRA_RESULT = "com.featherpdf.scan.result"
        const val EXTRA_TEST_IMAGE = "com.featherpdf.scan.testimage"
        const val EXTRA_TEST_CORNERS = "com.featherpdf.scan.testcorners"
        private const val REQ_CAMERA = 7

        /** A photograph the right way up (as its EXIF says it was held), no larger than `longest` pixels a side. */
        fun loadUpright(f: File, longest: Int): Bitmap? {
            val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeFile(f.path, o)
            if (o.outWidth <= 0 || o.outHeight <= 0) return null
            var sample = 1
            while (max(o.outWidth, o.outHeight) / (sample * 2) >= longest) sample *= 2
            val b = BitmapFactory.decodeFile(f.path, BitmapFactory.Options().apply { inSampleSize = sample }) ?: return null
            val turn = runCatching {
                when (ExifInterface(f.path).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)) {
                    ExifInterface.ORIENTATION_ROTATE_90 -> 90f
                    ExifInterface.ORIENTATION_ROTATE_180 -> 180f
                    ExifInterface.ORIENTATION_ROTATE_270 -> 270f
                    else -> 0f
                }
            }.getOrDefault(0f)
            if (turn == 0f) return b
            val r = Bitmap.createBitmap(b, 0, 0, b.width, b.height, Matrix().apply { postRotate(turn) }, true)
            if (r != b) b.recycle()
            return r
        }
    }
}

/** The photograph with four corner marks to drag onto the paper's corners; straightened() gives the page. */
class CropView(context: Context) : View(context) {
    private var photo: Bitmap? = null
    /** The paper's corners in the photograph's pixels: top left, top right, bottom right, bottom left (x, y each). */
    var corners = FloatArray(8)
        set(v) { field = v; invalidate() }
    private var dragging = -1
    private val density = resources.displayMetrics.density
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFF29B6F6.toInt(); strokeWidth = 3 * density; style = Paint.Style.STROKE }
    private val shade = Paint().apply { color = 0x66000000 }
    private val dot = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xCC29B6F6.toInt() }
    private val dotEdge = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE; strokeWidth = 2 * density; style = Paint.Style.STROKE }
    private val bmpPaint = Paint(Paint.FILTER_BITMAP_FLAG)

    fun setPhoto(b: Bitmap) {
        photo?.recycle()
        photo = b
        val ix = b.width * 0.06f
        val iy = b.height * 0.06f
        corners = floatArrayOf(ix, iy, b.width - ix, iy, b.width - ix, b.height - iy, ix, b.height - iy)
    }

    fun clear() { photo?.recycle(); photo = null; invalidate() }
    val hasPhoto get() = photo != null

    // the photograph fitted in the view: scale and offset
    private fun fit(): FloatArray {
        val b = photo ?: return floatArrayOf(1f, 0f, 0f)
        val pad = 16 * density
        val s = min((width - 2 * pad) / b.width, (height - 2 * pad) / b.height)
        return floatArrayOf(s, (width - b.width * s) / 2, (height - b.height * s) / 2)
    }

    override fun onDraw(canvas: Canvas) {
        canvas.drawColor(0xFF263238.toInt())
        val b = photo ?: return
        val (s, ox, oy) = fit().let { Triple(it[0], it[1], it[2]) }
        canvas.drawBitmap(b, null, android.graphics.RectF(ox, oy, ox + b.width * s, oy + b.height * s), bmpPaint)
        val p = Path()
        for (k in 0 until 4) {
            val x = ox + corners[2 * k] * s
            val y = oy + corners[2 * k + 1] * s
            if (k == 0) p.moveTo(x, y) else p.lineTo(x, y)
        }
        p.close()
        // outside the page darker
        val outside = Path().apply { addRect(ox, oy, ox + b.width * s, oy + b.height * s, Path.Direction.CW); addPath(p); fillType = Path.FillType.EVEN_ODD }
        canvas.drawPath(outside, shade)
        canvas.drawPath(p, line)
        for (k in 0 until 4) {
            val x = ox + corners[2 * k] * s
            val y = oy + corners[2 * k + 1] * s
            canvas.drawCircle(x, y, 14 * density, dot)
            canvas.drawCircle(x, y, 14 * density, dotEdge)
        }
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        val b = photo ?: return false
        val (s, ox, oy) = fit().let { Triple(it[0], it[1], it[2]) }
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                dragging = -1
                var best = 48 * density
                for (k in 0 until 4) {
                    val d = hypot(e.x - (ox + corners[2 * k] * s), e.y - (oy + corners[2 * k + 1] * s))
                    if (d < best) { best = d; dragging = k }
                }
                if (dragging >= 0) parent?.requestDisallowInterceptTouchEvent(true)
                return dragging >= 0
            }
            MotionEvent.ACTION_MOVE -> if (dragging >= 0) {
                corners[2 * dragging] = ((e.x - ox) / s).coerceIn(0f, b.width.toFloat())
                corners[2 * dragging + 1] = ((e.y - oy) / s).coerceIn(0f, b.height.toFloat())
                invalidate()
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> dragging = -1
        }
        return true
    }

    /** The page between the corners, straightened (as if photographed from straight above), white where nothing is. */
    fun straightened(): Bitmap? {
        val b = photo ?: return null
        fun d(a: Int, c: Int) = hypot(corners[2 * a] - corners[2 * c], corners[2 * a + 1] - corners[2 * c + 1])
        var w = (d(0, 1) + d(3, 2)) / 2
        var h = (d(0, 3) + d(1, 2)) / 2
        if (w < 20 || h < 20) return null
        val scale = min(1f, 2480f / max(w, h))
        w *= scale; h *= scale
        val out = Bitmap.createBitmap(w.roundToInt(), h.roundToInt(), Bitmap.Config.ARGB_8888)
        val c = Canvas(out)
        c.drawColor(Color.WHITE)
        val m = Matrix()
        m.setPolyToPoly(corners, 0, floatArrayOf(0f, 0f, w, 0f, w, h, 0f, h), 0, 4)
        c.drawBitmap(b, m, Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG))
        return out
    }
}
