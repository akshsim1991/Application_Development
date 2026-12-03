package com.featherpdf.android

import android.content.ContentProvider
import android.content.ContentValues
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import java.io.File
import java.io.FileNotFoundException

/**
 * Lends the copies in cache/share to the app a document is shared with (content://com.featherpdf.android.share/<name>),
 * read only, for the permission the share grants; and a downloaded update to Android's installer (Updater). The camera
 * app writes a page photographed for Scan to PDF to content://.../camera/<name> (cache/camera, for that one photo).
 */
class ShareProvider : ContentProvider() {
    private fun isCamera(uri: Uri) = uri.pathSegments.size == 2 && uri.pathSegments[0] == "camera"

    private fun fileOf(uri: Uri, forWriting: Boolean = false): File {
        val ctx = context ?: throw FileNotFoundException()
        val dir = File(ctx.cacheDir, if (isCamera(uri)) "camera" else "share")
        val name = uri.lastPathSegment ?: throw FileNotFoundException()
        val f = File(dir, name)
        if (f.parentFile?.canonicalPath != dir.canonicalPath || !(f.isFile || (forWriting && isCamera(uri)))) throw FileNotFoundException(name)
        return f
    }

    override fun onCreate() = true
    override fun getType(uri: Uri): String {
        val n = (uri.lastPathSegment ?: "").lowercase()
        return when {
            n.endsWith(".apk") -> APK
            n.endsWith(".pptx") -> "application/vnd.openxmlformats-officedocument.presentationml.presentation"
            n.endsWith(".docx") -> "application/vnd.openxmlformats-officedocument.wordprocessingml.document"
            n.endsWith(".xlsx") -> "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
            n.endsWith(".csv") -> "text/csv"
            n.endsWith(".txt") -> "text/plain"
            n.endsWith(".md") -> "text/markdown"
            n.endsWith(".png") -> "image/png"
            n.endsWith(".jpg") || n.endsWith(".jpeg") -> "image/jpeg"
            else -> "application/pdf"
        }
    }
    override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
        // the camera's photograph is written here (only under camera/); everything else is lent read only
        if (isCamera(uri) && mode.contains('w')) {
            val f = fileOf(uri, true)
            f.parentFile?.mkdirs()
            return ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_WRITE_ONLY or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE)
        }
        return ParcelFileDescriptor.open(fileOf(uri), ParcelFileDescriptor.MODE_READ_ONLY)
    }

    override fun query(uri: Uri, projection: Array<out String>?, selection: String?, selectionArgs: Array<out String>?, sortOrder: String?): Cursor {
        val f = fileOf(uri)
        val cols = projection ?: arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE)
        val c = MatrixCursor(cols)
        c.addRow(cols.map { if (it == OpenableColumns.DISPLAY_NAME) f.name else if (it == OpenableColumns.SIZE) f.length() else null }.toTypedArray())
        return c
    }

    override fun insert(uri: Uri, values: ContentValues?): Uri? = null
    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?) = 0
    override fun update(uri: Uri, values: ContentValues?, selection: String?, selectionArgs: Array<out String>?) = 0

    companion object {
        const val AUTHORITY = "com.featherpdf.android.share"
        const val APK = "application/vnd.android.package-archive"   // an update downloaded by Updater
    }
}
