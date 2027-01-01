package com.featherpdf.engine;

import java.nio.ByteBuffer;

/**
 * The shared Feather PDF engine (the same C++ code as the Windows and Mac apps), through bridge.cpp.
 * Plain Java without Android classes, so it is also tested on a desktop Java (tests/android/bridge_check.sh).
 * Coordinates on a page are PDF points with the origin at the bottom left. Every call is safe from any thread:
 * the bridge lets one in at a time.
 */
public final class Engine {
    private Engine() {}

    /** What the engine asks of the system: Android's cryptography and picture classes (or a desktop Java's). */
    public interface SystemHooks {
        /** SHA-256, -384 or -512 (alg = 256, 384, 512) of data. */
        byte[] hash(int alg, byte[] data);
        /** AES without padding, CBC with iv or ECB when iv is null; in is a multiple of 16 bytes. */
        byte[] aes(boolean cbc, byte[] key, byte[] iv, byte[] in);
        byte[] random(int n);
        /** PNG or JPEG of w x h BGRA pixels. */
        byte[] encodeImage(byte[] bgra, int w, int h, boolean jpeg, int quality, boolean alpha);
        /** A picture file as 4 bytes width, 4 bytes height (big-endian), then BGRA pixels; null if it is not one. */
        byte[] decodeImage(String path);
    }

    /** Outcomes of open(). */
    public static final int OPEN_OK = 0, OPEN_PASSWORD_NEEDED = 4, OPEN_WRONG_PASSWORD = 5;
    /** Page colours for render(). */
    public static final int COLOURS_NORMAL = 0, COLOURS_NIGHT = 1, COLOURS_DIMMED = 2, COLOURS_BLACKBOARD = 3, COLOURS_BLACKBOARD_ORIGINAL = 4;
    /** Kinds for addMarkup(). */
    public static final int MARKUP_HIGHLIGHT = 0, MARKUP_UNDERLINE = 1, MARKUP_STRIKEOUT = 2;

    private static boolean loaded;

    /** Loads the native library and PDFium. Returns null, or why it could not start. */
    public static synchronized String start(SystemHooks hooks) {
        if (!loaded) {
            try {
                System.loadLibrary("featherpdf");
            } catch (UnsatisfiedLinkError e) {
                return "The Feather PDF engine could not be loaded: " + e.getMessage();
            }
            loaded = true;
        }
        return init(hooks);
    }

    static native String init(SystemHooks hooks);

    public static native long open(String path, String password, int[] result);
    public static native String describe(int result, String name);
    public static native void close(long doc);

    public static native int pageCount(long doc);
    /** Width, height (points) of each page in turn. */
    public static native float[] pageSizes(long doc);
    public static native boolean render(long doc, int page, ByteBuffer rgba, int width, int height, int stride,
                                        int startX, int startY, int sizeX, int sizeY, int colourMode);
    public static native float[] pageToDevice(long doc, int page, int sizeX, int sizeY, float[] points);
    public static native float[] deviceToPage(long doc, int page, int sizeX, int sizeY, float x, float y);

    /** Left, bottom, right, top of each line of the text between two points. */
    public static native float[] selectionRects(long doc, int page, float x1, float y1, float x2, float y2);
    public static native String selectionText(long doc, int page, float x1, float y1, float x2, float y2);

    /** Kind (0 text, 1 picture), left, bottom, right, top of each block edit mode outlines. */
    public static native float[] editableBlocks(long doc, int page);
    /**
     * The paragraph at a point (null if none), kept for replaceParagraph(). info (11 values): left, top, width, height,
     * size, bold, italic, family (0 sans, 1 serif, 2 mono), colour (ARGB), lines, alignment.
     */
    public static native String paragraphAt(long doc, int page, float x, float y, double[] info);
    /** Null when done, else why not. */
    public static native String replaceParagraph(long doc, String text, int family, boolean bold, boolean italic, double size, int color);

    /** The equation at a point (null if none; with any, a line of text read as one), kept for replaceEquation(). info (6): size, left, bottom, right, top, 1 when it may be read wrongly (two lines). */
    public static native String equationAt(long doc, int page, float x, float y, boolean any, double[] info);
    /** Sets the equation found last again (empty: removes it). Null when done, else why not. */
    public static native String replaceEquation(long doc, String source, double size);
    /** A new equation starting at (x, y) on its baseline. Null when done, else why not. */
    public static native String insertEquation(long doc, int page, double x, double y, String source, double size, int color);
    /** The equation drawn for a preview: ARGB pixels, dims gets width and height; null when the notation is wrong (error[0] says why). */
    public static native int[] equationPreview(String source, double size, double scale, int[] dims, String[] error);
    /** x² and x₂: the text as superscripts (kind 1) or subscripts (-1), or plain again when it already is. */
    public static native String scriptText(String text, int kind);
    public static native boolean addTextBox(long doc, int page, double x, double y, String text, double size, int color);

    public static native boolean addMarkup(long doc, int page, int kind, float[] rects, int color);
    public static native boolean addInk(long doc, int page, float[][] strokes, int color, float width);
    public static native boolean addNote(long doc, int page, float x, float y, String text, int color);
    /** The annotation at a point, or -1; kindAndText[0] gets its kind, [1] its comment. */
    public static native int annotAt(long doc, int page, float x, float y, String[] kindAndText);
    public static native boolean removeAnnot(long doc, int page, int index);
    public static native boolean setAnnotText(long doc, int page, int index, String text);

    /** Page, left, bottom, right, top of each match. */
    public static native float[] find(long doc, String query, boolean matchCase, boolean wholeWord);
    /** "depth TAB page TAB title" for each bookmark, depth first. */
    public static native String[] bookmarks(long doc);

    public static native boolean rotatePages(long doc, int[] pages, int quarterTurns);
    public static native boolean deletePages(long doc, int[] pages);
    public static native boolean undo(long doc);
    public static native boolean redo(long doc);
    public static native boolean canUndo(long doc);
    public static native boolean canRedo(long doc);
    public static native boolean isModified(long doc);
    /** Names the file could be given, best first, made from the document (its heading, its title, with its date). */
    public static native String[] suggestNames(long doc);
    /** A typed name made one every system accepts, without ".pdf"; empty when nothing usable is left. */
    public static native String cleanName(String name);
    /** Renames the file at path in its folder, never over another file: "ok|same|exists|invalid|nofile|failed newPath". */
    public static native String renameFile(String path, String name);
    /**
     * Comment threads (review.hpp). The filter: status (0 all, 1 open, 2 resolved, 3 accepted, 4 rejected, 5 cancelled,
     * 6 completed, 7 no review status), author and kind ("" for any), page (0-based, -1 for every page), words ("" for any).
     * [0] every author, [1] every kind, [2] how many comments in all; then one entry a comment the filter lets through:
     * object, page, kind, author, date, text, quoted, status shown, review state, set by, resolved (0/1), resolved by,
     * number of replies, then each reply's object, author, date, text. Each field ends with U+001F.
     */
    public static native String[] comments(long doc, int status, String author, String kind, int page, String words);
    /** A reply to a comment or to a reply (its object number). One undo step. */
    public static native boolean commentReply(long doc, int object, String author, String text);
    public static native boolean commentResolve(long doc, int object, boolean resolved, String author);
    /** state: 0 clears it, 1 Accepted, 2 Rejected, 3 Cancelled, 4 Completed. */
    public static native boolean commentState(long doc, int object, int state, String author);
    /** Deletes a reply, with the replies to it. */
    public static native boolean commentRemoveReply(long doc, int object);
    /** The review summary (Markdown) of the comments the filter lets through. */
    public static native String commentSummary(long doc, int status, String author, String kind, int page, String words);
    /**
     * Blur out (the desktop apps' Blur out): areas holds page, left, bottom, right, top for each area. What is under them
     * is taken out of the file and a blurred picture put in its place; the rest of the page stays. One undo step.
     * Null when done (counts, 4 values: areas, text removed, redrawn, removed), else why not.
     */
    public static native String blurOut(long doc, float[] areas, int[] counts);
    /** Every place the words appear, as areas for blurOut (page, left, bottom, right, top each). */
    public static native float[] blurFind(long doc, String words, boolean matchCase);
    /** The picture (kind 0), paragraph (1), table (2) or drawn shape (3) at a point: kind, left, bottom, right, top; null if none. */
    public static native float[] objectAt(long doc, int page, float x, float y);

    /** Formats for exportTo(). */
    public static final int EXPORT_PNG = 0, EXPORT_JPEG = 1, EXPORT_TEXT = 2, EXPORT_MARKDOWN = 3, EXPORT_WORD = 4, EXPORT_EXCEL = 5,
                            EXPORT_CSV = 6, EXPORT_POWERPOINT = 7;
    /**
     * Every page as another kind of file at path (pictures: path-1.png, path-2.png ...). Null when done (made[0]: pages,
     * tables or pictures written; first[0]: the first file), else why not.
     */
    public static native String exportTo(long doc, int format, String path, int dpi, int[] made, String[] first);

    /** Every piece of sensitive information of the kinds (bits; 0: all): "kind name TAB page TAB text" each. */
    public static native String[] findSensitive(long doc, int kinds);
    /** Marks the chosen findings (their numbers in the last findSensitive) for redaction; how many boxes were added. */
    public static native int markSensitive(long doc, int[] chosen);
    /** Marks areas for redaction: page, left, bottom, right, top each. */
    public static native void markRedaction(long doc, float[] areas);
    /** The marks waiting: page, left, bottom, right, top each. */
    public static native float[] redactionMarks(long doc);
    public static native void clearRedactionMarks(long doc);
    /** Removes everything under the marks for good (those pages become pictures). Null when done (pages[0]: pages changed), else why not. */
    public static native String applyRedactions(long doc, int[] pages);

    /**
     * Pictures (pages in order, as the camera took them) as a new PDF at outPath; dpi gives each picture's resolution, so
     * its page is the size of the paper. Null when done (pages[0]: pages made), else why not.
     */
    public static native String scansToPdf(String[] files, float[] dpi, String outPath, int[] pages);

    /** Who made Feather PDF, its history, credits and how to write to the developer (shared with the desktop apps). */
    public static native String aboutCredits();
    public static native String feedbackAddress();

    /** E-invoice inside the PDF: {present, readable, errors, warnings, file name, headline, the invoice in words and the check}. */
    public static native String[] invoiceShow(long doc);
    /** The e-invoice's XML, or null when there is none. */
    public static native byte[] invoiceXml(long doc);
    /** The e-invoice and its check as a PDF report, or null. */
    public static native byte[] invoiceReport(long doc);
    /** The form ("Name: value" lines) read from an ordinary invoice's pages, to check and correct before making one. */
    public static native String invoiceDraft(long doc);
    /** What is wrong with an edited form, one problem a line; empty when it can be made. */
    public static native String invoiceFormProblems(String form);
    /** A Factur-X PDF/A-3 made of the document and the form, or null with error[0] saying why not. */
    public static native byte[] invoiceMake(long doc, String form, String[] error);

    /** Accessible PDFs (PDF/UA): {the tags plan as text, parts, pictures, pictures without a description, has tags ("1"), meets PDF/UA ("1")}. */
    public static native String[] uaPlan(long doc);
    /** The kinds of part a plan line can name. */
    public static native String uaKinds();
    /** Tags the document after the edited plan: {"1", notes, parts, pages, pictures, described, annotations, rules still not met}, or {"0", why}. */
    public static native String[] uaTag(long doc, String plan);
    /** The PDF/UA check as a PDF report, or null. */
    public static native byte[] uaReport(long doc);
    // ---- reading mode: the text reflowed to the screen's width ----
    public static final int BLOCK_HEADING = 0, BLOCK_PARAGRAPH = 1, BLOCK_BULLET = 2, BLOCK_TABLE = 3, BLOCK_FIGURE = 4;
    /** The body text's size (points), from the first pages: what makes a line a heading. */
    public static native float readingBodySize(long doc);
    /** A page's blocks in reading order: kind, level, bold, left, bottom, right, top, text (split by U+001F); a table's
     *  text is its rows split by U+001E, each row's cells by U+001D. Page numbers and words over pictures left out. */
    public static native String[] readingPage(long doc, int page, float body);
    /** A stylus stroke: page points (x, y pairs) and the pressure at each (0..1). */
    public static native boolean addPressureInk(long doc, int page, float[] points, float[] pressure, int color, float width);

    // ---- printing (shared/impose) ----
    /** The pages as they print (comments, drawings and filled fields made part of them), for the system's print window. */
    public static native byte[] printCopy(long doc);
    /** A booklet's sheets: binding 0 left, 1 right; paper in points; turnBacks for printers that flip on the long edge. */
    public static native byte[] booklet(long doc, int binding, float paperW, float paperH, boolean turnBacks);
    /** A poster of a page: across > 0 sheets wide, else scale times the page's size. */
    public static native byte[] poster(long doc, int page, int across, float scale, float paperW, float paperH);
    /** {across, down, landscape 0/1, poster width mm, poster height mm}. */
    public static native int[] posterPlan(long doc, int page, int across, float scale, float paperW, float paperH);
    /** The paper most used in a country (ISO code): {width, height} in points. */
    public static native float[] localPaper(String country);
    public static native byte[] bytesToSave(long doc);
    public static native void markSaved(long doc);
}
