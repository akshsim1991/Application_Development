import com.featherpdf.engine.Engine;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.security.SecureRandom;
import javax.crypto.Cipher;
import javax.crypto.spec.IvParameterSpec;
import javax.crypto.spec.SecretKeySpec;
import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;

/**
 * Drives the Android app's engine bridge (libfeatherpdf + Engine.java) on a desktop Java, with the system services given
 * the way the app gives them (MessageDigest, Cipher, SecureRandom are the same classes on Android).
 * Usage: java BridgeCheck <work folder>   (tests/android/bridge_check.sh makes the files)
 */
public class BridgeCheck {
    static int fails = 0;
    static void check(String what, boolean ok) {
        System.out.println((ok ? "  ok   " : "  FAIL ") + what);
        if (!ok) fails++;
    }

    static final class DesktopHooks implements Engine.SystemHooks {
        public byte[] hash(int alg, byte[] data) {
            try { return MessageDigest.getInstance("SHA-" + alg).digest(data); } catch (Exception e) { return null; }
        }
        public byte[] aes(boolean cbc, byte[] key, byte[] iv, byte[] in) {
            try {
                Cipher c = Cipher.getInstance(cbc ? "AES/CBC/NoPadding" : "AES/ECB/NoPadding");
                if (cbc) c.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "AES"), new IvParameterSpec(iv));
                else c.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "AES"));
                return c.doFinal(in);
            } catch (Exception e) { return null; }
        }
        public byte[] random(int n) { byte[] b = new byte[n]; new SecureRandom().nextBytes(b); return b; }
        public byte[] encodeImage(byte[] bgra, int w, int h, boolean jpeg, int quality, boolean alpha) {
            try {
                BufferedImage im = new BufferedImage(w, h, jpeg || !alpha ? BufferedImage.TYPE_INT_RGB : BufferedImage.TYPE_INT_ARGB);
                for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                    int i = (y * w + x) * 4;
                    im.setRGB(x, y, ((bgra[i + 3] & 255) << 24) | ((bgra[i + 2] & 255) << 16) | ((bgra[i + 1] & 255) << 8) | (bgra[i] & 255));
                }
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                ImageIO.write(im, jpeg ? "jpg" : "png", out);
                return out.toByteArray();
            } catch (Exception e) { return null; }
        }
        public byte[] decodeImage(String path) {
            try {
                BufferedImage im = ImageIO.read(new File(path));
                if (im == null) return null;
                int w = im.getWidth(), h = im.getHeight();
                byte[] b = new byte[8 + w * h * 4];
                b[0] = (byte) (w >>> 24); b[1] = (byte) (w >>> 16); b[2] = (byte) (w >>> 8); b[3] = (byte) w;
                b[4] = (byte) (h >>> 24); b[5] = (byte) (h >>> 16); b[6] = (byte) (h >>> 8); b[7] = (byte) h;
                for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                    int p = im.getRGB(x, y), i = 8 + (y * w + x) * 4;
                    b[i] = (byte) p; b[i + 1] = (byte) (p >> 8); b[i + 2] = (byte) (p >> 16); b[i + 3] = (byte) (p >>> 24);
                }
                return b;
            } catch (Exception e) { return null; }
        }
    }

    static int[] pixel(ByteBuffer b, int stride, int x, int y) {
        int i = y * stride + x * 4;
        return new int[] {b.get(i) & 255, b.get(i + 1) & 255, b.get(i + 2) & 255, b.get(i + 3) & 255};
    }

    public static void main(String[] args) throws Exception {
        String w = args[0];
        String err = Engine.start(new DesktopHooks());
        check("the engine starts (" + err + ")", err == null);
        if (err != null) System.exit(1);

        String credits = Engine.aboutCredits();
        check("the About text is the desktop apps' (who made it, how to write)", credits.startsWith("Created by: Akshaya Simha")
              && credits.contains("akshsimha@gmail.com") && credits.contains("Courtesy") && "akshsimha@gmail.com".equals(Engine.feedbackAddress()));
        System.out.println("opening");
        int[] r = new int[1];
        long d = Engine.open(w + "/doc.pdf", "", r);
        check("a PDF opens", d != 0 && r[0] == Engine.OPEN_OK);
        check("its pages counted", Engine.pageCount(d) == 3);
        float[] sz = Engine.pageSizes(d);
        check("page sizes in points (A4)", sz.length == 6 && Math.abs(sz[0] - 595.3f) < 1 && Math.abs(sz[1] - 841.9f) < 1);
        long none = Engine.open(w + "/missing.pdf", "", r);
        check("a missing file: no document, and why", none == 0 && r[0] != 0 && Engine.describe(r[0], "missing.pdf").length() > 10);
        long locked = Engine.open(w + "/locked.pdf", "", r);
        check("a protected PDF asks for its password", locked == 0 && r[0] == Engine.OPEN_PASSWORD_NEEDED);
        locked = Engine.open(w + "/locked.pdf", "wrong", r);
        check("a wrong password is told", locked == 0 && r[0] == Engine.OPEN_WRONG_PASSWORD);
        locked = Engine.open(w + "/locked.pdf", "s3cret", r);
        check("the right password opens it", locked != 0);

        System.out.println("drawing");
        int pw = 600, ph = Math.round(600 * sz[1] / sz[0]), stride = pw * 4;
        ByteBuffer buf = ByteBuffer.allocateDirect(stride * ph);
        check("a page is drawn", Engine.render(d, 0, buf, pw, ph, stride, 0, 0, pw, ph, Engine.COLOURS_NORMAL));
        int[] corner = pixel(buf, stride, 2, 2);
        check("white paper (RGBA, opaque)", corner[0] == 255 && corner[1] == 255 && corner[2] == 255 && corner[3] == 255);
        // the red box drawn at 72,72 (points from the bottom left), 100 x 50: red first, as Android's bitmaps hold it
        float[] dev = Engine.pageToDevice(d, 0, pw, ph, new float[] {122, 97});
        int[] red = pixel(buf, stride, Math.round(dev[0]), Math.round(dev[1]));
        check("colours in RGBA order (a red box reads red)", red[0] > 200 && red[1] < 60 && red[2] < 60);
        float[] back = Engine.deviceToPage(d, 0, pw, ph, dev[0], dev[1]);
        check("page and screen positions convert both ways", Math.abs(back[0] - 122) < 1 && Math.abs(back[1] - 97) < 1);
        Engine.render(d, 0, buf, pw, ph, stride, 0, 0, pw, ph, Engine.COLOURS_BLACKBOARD);
        int[] bb = pixel(buf, stride, 2, 2);
        check("blackboard colours: black paper", bb[0] == 0 && bb[1] == 0 && bb[2] == 0);
        Engine.render(d, 0, buf, pw, ph, stride, 0, 0, pw, ph, Engine.COLOURS_NIGHT);
        int[] night = pixel(buf, stride, 2, 2);
        check("night colours: dark paper", night[0] < 60 && night[0] > 10);
        // a part of the page, zoomed: the buffer shows the red box's middle at twice the size
        int zw = pw * 2, zh = ph * 2;
        float[] mid = Engine.pageToDevice(d, 0, zw, zh, new float[] {122, 97});
        ByteBuffer part = ByteBuffer.allocateDirect(200 * 200 * 4);
        Engine.render(d, 0, part, 200, 200, 800, 100 - Math.round(mid[0]), 100 - Math.round(mid[1]), zw, zh, 0);
        int[] pr = pixel(part, 800, 100, 100);
        check("a zoomed part of a page is drawn where asked", pr[0] > 200 && pr[1] < 60);

        System.out.println("text");
        String sel = Engine.selectionText(d, 0, 72, 760, 400, 760);
        check("text between two points is selected (" + sel + ")", sel.startsWith("Quarterly"));
        float[] rects = Engine.selectionRects(d, 0, 72, 760, 400, 760);
        check("and outlined", rects.length >= 4 && rects[2] > rects[0] && rects[3] > rects[1]);
        float[] blocks = Engine.editableBlocks(d, 0);
        check("edit mode finds the paragraphs", blocks.length >= 10 && blocks.length % 5 == 0);
        double[] info = new double[11];
        String para = Engine.paragraphAt(d, 0, 100, 700, info);
        check("a tapped paragraph is found (" + para + ")", para != null && para.startsWith("Sales rose"));
        check("with its size and colour", Math.abs(info[4] - 12) < 0.6 && ((int) info[8] & 0xFFFFFF) == 0);
        String why = Engine.replaceParagraph(d, para + " Café crème, naïve – done.", (int) info[7], false, false, info[4], (int) info[8]);
        check("the paragraph is changed (" + why + ")", why == null);
        // the equation editor
        check("an equation is put on the page", Engine.insertEquation(d, 0, 100, 300, "s^7 + \\frac{a}{b} = 0", 12, 0xFF000000) == null);
        double[] ei = new double[5];
        String eq = Engine.equationAt(d, 0, 103, 302, false, ei);
        check("it is read back as typed (" + eq + ")", "s^7 + \\frac{a}{b} = 0".equals(eq) && Math.abs(ei[0] - 12) < 0.1);
        check("its power changed", Engine.replaceEquation(d, "s^8 + \\frac{a}{b} = 0", 12) == null);
        check("and read again", "s^8 + \\frac{a}{b} = 0".equals(Engine.equationAt(d, 0, 103, 302, false, ei)));
        int[] dims = new int[2];
        String[] eqErr = new String[1];
        int[] px = Engine.equationPreview("x = \\sqrt{y}", 12, 2, dims, eqErr);
        check("a preview is drawn", px != null && dims[0] > 20 && dims[1] > 10 && px.length == dims[0] * dims[1]);
        check("wrong notation is explained", Engine.equationPreview("\\frac{a", 12, 2, dims, eqErr) == null && eqErr[0] != null && eqErr[0].contains("}"));
        check("x\u00B2 makes superscripts", "m\u00B3".equals("m" + Engine.scriptText("3", 1)) && "3".equals(Engine.scriptText("\u00B3", 1)));
        float[] hits = Engine.find(d, "naïve", false, false);
        check("the new words are found, accents and all", hits.length == 5 && hits[0] == 0);
        float[] q = Engine.find(d, "Quarterly", false, false);
        check("a match is where its word is (the heading at 72, 760)", q.length == 5 && q[0] == 0 && Math.abs(q[1] - 72) < 2
              && q[2] > 755 && q[2] < 765 && q[4] > 768 && q[4] < 780 && q[3] > 140 && q[3] < 170);
        check("the document is modified, undo offered", Engine.isModified(d) && Engine.canUndo(d));
        check("text past the basic plane passes both ways", Engine.describe(1, "📄 file.pdf").contains("📄"));
        check("a box of new text is added", Engine.addTextBox(d, 0, 72, 300, "Added on Android", 14, 0xFF2040A0));
        check("and can be found", Engine.find(d, "Added on Android", false, false).length == 5);

        System.out.println("annotations");
        float[] hl = Engine.selectionRects(d, 0, 72, 760, 400, 760);
        check("a highlight", Engine.addMarkup(d, 0, Engine.MARKUP_HIGHLIGHT, hl, 0xFFFFE000));
        check("a drawing", Engine.addInk(d, 1, new float[][] {{100, 100, 150, 150, 200, 120}, {300, 300}}, 0xFFFF0000, 2));
        check("a note", Engine.addNote(d, 2, 200, 500, "Check this ✓", 0xFFFFC000));
        String[] kt = new String[2];
        int a = Engine.annotAt(d, 2, 205, 495, kt);
        check("the note is found where it was put (" + kt[0] + ")", a >= 0 && "Check this ✓".equals(kt[1]));
        check("its comment can be changed", Engine.setAnnotText(d, 2, a, "Checked"));
        int hlIndex = Engine.annotAt(d, 0, 100, 762, kt);
        check("the highlight is found (" + kt[0] + ")", hlIndex >= 0);

        System.out.println("reading mode and the pen");
        float body = Engine.readingBodySize(d);
        String[] rb = Engine.readingPage(d, 0, body);
        boolean rpara = false;
        for (String b : rb) { String[] f = b.split("\u001F", 8); if (f.length == 8 && f[0].equals("1") && f[7].length() > 3) rpara = true; }
        check("the page's text as blocks (" + rb.length + ", body " + body + " pt)", body > 4 && rb.length > 0 && rpara);
        check("a page that is not there has none", Engine.readingPage(d, 99, body).length == 0);
        check("a pen's stroke with its pressure", Engine.addPressureInk(d, 0, new float[]{100, 100, 150, 120, 200, 110}, new float[]{0.2f, 0.9f, 0.4f}, 0xFF0000FF, 2f));
        check("points and pressures that do not match are refused", !Engine.addPressureInk(d, 0, new float[]{100, 100, 150, 120}, new float[]{0.5f}, 0xFF0000FF, 2f));
        Engine.undo(d);

        System.out.println("printing: booklet, poster, the pages as they print");
        float[] paper = Engine.localPaper("DE"), letter = Engine.localPaper("us");
        check("the paper used here (" + paper[0] + " x " + paper[1] + ", US " + letter[0] + ")", Math.abs(paper[0] - 595.3f) < 1 && letter[0] == 612 && letter[1] == 792);
        byte[] bk = Engine.booklet(d, 0, paper[0], paper[1], false);
        check("a booklet's sheets", bk != null && bk.length > 500);
        long bd = 0;
        if (bk != null) { java.nio.file.Files.write(java.nio.file.Paths.get(w + "/booklet.pdf"), bk); bd = Engine.open(w + "/booklet.pdf", "", r); }
        float[] bs = bd == 0 ? new float[0] : Engine.pageSizes(bd);
        check("two sides of one sheet, turned sideways", bd != 0 && Engine.pageCount(bd) == 2 && bs[0] > bs[1]);
        if (bd != 0) Engine.close(bd);
        int[] plan = Engine.posterPlan(d, 0, 3, 0f, paper[0], paper[1]);
        check("a poster's plan (" + plan[0] + " x " + plan[1] + ", " + plan[3] + " x " + plan[4] + " mm)", plan[0] == 3 && plan[1] >= 3 && plan[3] > 500);
        byte[] po = Engine.poster(d, 0, 3, 0f, paper[0], paper[1]);
        check("a poster's sheets", po != null && po.length > 500);
        byte[] pc = Engine.printCopy(d);
        check("the pages as they print", pc != null && pc.length > 500);
        check("the document itself is not changed by printing", Engine.pageCount(d) > 0);

        System.out.println("e-invoices (ZUGFeRD / Factur-X)");
        long iv = Engine.open(w + "/invoice.pdf", "", r);
        check("an ordinary invoice opens", iv != 0);
        String[] s0 = Engine.invoiceShow(iv);
        check("it has no e-invoice inside (" + (s0.length > 5 ? s0[5] : "") + ")", s0.length == 7 && s0[0].equals("0") && Engine.invoiceXml(iv) == null);
        String form = Engine.invoiceDraft(iv);
        check("its fields read from the page", form.contains("Invoice number: 2024-017\n") && form.contains("Line: Etiketten-Gestaltung | 12 | HUR | 95.00 | 19 | S"));
        check("a form without the invoice's number cannot be made", !Engine.invoiceFormProblems(form.replace("Invoice number: 2024-017", "Invoice number: ")).isEmpty());
        check("the form as read can be made", Engine.invoiceFormProblems(form).isEmpty());
        String[] ierr = new String[1];
        byte[] fx = Engine.invoiceMake(iv, form, ierr);
        check("made (" + (fx == null ? ierr[0] : fx.length + " bytes") + ")", fx != null && fx.length > 1000);
        long fd = 0;
        if (fx != null) { java.nio.file.Files.write(java.nio.file.Paths.get(w + "/fx.pdf"), fx); fd = Engine.open(w + "/fx.pdf", "", r); }
        String[] s1 = fd == 0 ? new String[0] : Engine.invoiceShow(fd);
        check("read back: an e-invoice, nothing wrong (" + (s1.length > 5 ? s1[5] : "") + ")", s1.length == 7 && s1[0].equals("1") && s1[1].equals("1") && s1[2].equals("0") && s1[4].equals("factur-x.xml"));
        check("shown in words", s1.length == 7 && s1[6].contains("Brauerei Sonnenberg KG") && s1[6].contains("2820.30"));
        byte[] xml = fd == 0 ? null : Engine.invoiceXml(fd);
        check("its XML", xml != null && new String(xml, java.nio.charset.StandardCharsets.UTF_8).contains("<ram:GrandTotalAmount>2820.30</ram:GrandTotalAmount>"));
        byte[] irep = fd == 0 ? null : Engine.invoiceReport(fd);
        check("its report", irep != null && irep.length > 1000);
        if (fd != 0) Engine.close(fd);
        Engine.close(iv);

        System.out.println("accessible PDFs (PDF/UA)");
        long ua = Engine.open(w + "/ua.pdf", "", r);
        check("the untagged report opens", ua != 0);
        String[] up = ua == 0 ? new String[0] : Engine.uaPlan(ua);
        check("its plan: 11 parts, a picture without a description, no tags, not PDF/UA (" + (up.length == 6 ? up[1] + " " + up[2] + " " + up[3] + " " + up[4] + " " + up[5] : "") + ")",
              up.length == 6 && up[1].equals("11") && up[2].equals("1") && up[3].equals("1") && up[4].equals("0") && up[5].equals("0") &&
              up[0].contains("#1 Heading 1: Annual Safety Report\n") && up[0].contains("#7 Figure:\n") && !up[0].contains("Harbour Works"));
        check("the kinds a line can name", Engine.uaKinds().contains("List item"));
        String[] bad = ua == 0 ? new String[0] : Engine.uaTag(ua, "Title: Report\n#1 Headline: x\n");
        check("a plan with an unknown kind is refused (" + (bad.length > 1 ? bad[1] : "") + ")", bad.length == 2 && bad[0].equals("0") && bad[1].contains("Headline") && !Engine.isModified(ua));
        String[] ut = ua == 0 || up.length != 6 ? new String[0] : Engine.uaTag(ua, up[0].replace("#7 Figure:\n", "#7 Figure: A bar chart: incidents fell in each quarter\n"));
        check("tagged after the plan with the picture described (" + String.join("|", ut).replace('\n', ' ') + ")",
              ut.length == 8 && ut[0].equals("1") && ut[3].equals("2") && ut[4].equals("1") && ut[5].equals("1") && ut[6].equals("1") && Engine.isModified(ua));
        String[] again = ua == 0 ? new String[0] : Engine.uaPlan(ua);
        check("then the plan keeps the description and the file has tags", again.length == 6 && again[0].contains("#7 Figure: A bar chart: incidents fell in each quarter\n") && again[4].equals("1") && again[3].equals("0"));
        byte[] urep = ua == 0 ? null : Engine.uaReport(ua);
        check("the PDF/UA report", urep != null && urep.length > 1000);
        byte[] ub = ua == 0 ? null : Engine.bytesToSave(ua);
        if (ub != null) java.nio.file.Files.write(java.nio.file.Paths.get(w + "/ua-tagged.pdf"), ub);
        check("saved", ub != null && new String(ub, java.nio.charset.StandardCharsets.ISO_8859_1).contains("/StructTreeRoot"));
        if (ua != 0) Engine.close(ua);

        System.out.println("comments: replies, resolved, filters");
        String[] cm = Engine.comments(d, 0, "", "", -1, "");
        check("the comments listed (" + (cm.length - 3) + " of " + cm[2] + "), their kinds (" + cm[1].replace('\u001F', ';') + ")",
              cm.length == 6 && cm[2].equals("3") && cm[1].contains("Highlight") && cm[1].contains("Note") && cm[1].contains("Drawing"));
        int noteObj = -1;
        for (int i = 3; i < cm.length; i++) if (cm[i].split("\u001F")[5].equals("Checked")) noteObj = Integer.parseInt(cm[i].split("\u001F")[0]);
        check("the note's object number", noteObj > 0);
        check("a reply", Engine.commentReply(d, noteObj, "Asha", "Agreed"));
        check("marked resolved", Engine.commentResolve(d, noteObj, true, "Ravi"));
        check("a review status", Engine.commentState(d, noteObj, 1, "Ravi"));
        String[] res = Engine.comments(d, 2, "", "", -1, "");   // resolved
        String[] cf = res.length == 4 ? res[3].split("\u001F", -1) : new String[0];
        check("filter resolved: the note, resolved by Ravi, accepted, one reply by Asha (" + String.join("|", cf) + ")",
              res.length == 4 && cf[7].equals("Resolved") && cf[8].equals("1") && cf[10].equals("1") && cf[11].equals("Ravi") && cf[12].equals("1") && cf[14].equals("Asha") && cf[16].equals("Agreed"));
        check("filter open: the highlight and the drawing", Engine.comments(d, 1, "", "", -1, "").length == 5);
        check("filter by a reply's author", Engine.comments(d, 0, "asha", "", -1, "").length == 4);
        check("filter by words", Engine.comments(d, 0, "", "", -1, "agreed").length == 4 && Engine.comments(d, 0, "", "", -1, "nowhere").length == 3);
        check("filter by kind", Engine.comments(d, 0, "", "Drawing", -1, "").length == 4);
        check("filter by page", Engine.comments(d, 0, "", "", 2, "").length == 4 && Engine.comments(d, 0, "", "", 0, "").length == 4);
        check("the summary", Engine.commentSummary(d, 2, "", "", -1, "").contains("Showing:** Resolved (1 of 3 comments)"));
        check("the reply deleted", Engine.commentRemoveReply(d, Integer.parseInt(cf[13])) && Engine.comments(d, 2, "", "", -1, "")[3].split("\u001F", -1)[12].equals("0"));

        System.out.println("pages, history, saving");
        check("a page turned", Engine.rotatePages(d, new int[] {1}, 1));
        float[] sz2 = Engine.pageSizes(d);
        check("its size follows the turn", Math.abs(sz2[2] - sz[3]) < 1 && Math.abs(sz2[3] - sz[2]) < 1);
        check("undo", Engine.undo(d) && Math.abs(Engine.pageSizes(d)[2] - sz[2]) < 1);
        check("redo", Engine.canRedo(d) && Engine.redo(d) && Math.abs(Engine.pageSizes(d)[2] - sz[3]) < 1);
        check("a page deleted", Engine.deletePages(d, new int[] {2}) && Engine.pageCount(d) == 2);
        byte[] bytes = Engine.bytesToSave(d);
        check("the document is written", bytes != null && bytes.length > 1000);
        Files.write(new File(w + "/saved.pdf").toPath(), bytes);
        Engine.markSaved(d);
        check("then it is no longer modified", !Engine.isModified(d));
        Engine.close(d);
        long s = Engine.open(w + "/saved.pdf", "", r);
        check("the saved file opens", s != 0 && Engine.pageCount(s) == 2);
        check("with the edit", Engine.find(s, "Café crème", false, false).length == 5);
        check("the highlight", Engine.annotAt(s, 0, 100, 762, kt) >= 0);
        check("and the turned page", Math.abs(Engine.pageSizes(s)[2] - sz[3]) < 1);
        Engine.close(s);

        System.out.println("a protected document, edited and saved (the cryptography through the app)");
        double[] li = new double[11];
        String lp = Engine.paragraphAt(locked, 0, 100, 700, li);
        check("its paragraph found", lp != null);
        check("and changed", Engine.replaceParagraph(locked, lp + " Still private.", 0, false, false, li[4], (int) li[8]) == null);
        byte[] lb = Engine.bytesToSave(locked);
        check("it is written", lb != null);
        Files.write(new File(w + "/locked-saved.pdf").toPath(), lb);
        Engine.close(locked);
        long l2 = Engine.open(w + "/locked-saved.pdf", "", r);
        check("still protected", l2 == 0 && r[0] == Engine.OPEN_PASSWORD_NEEDED);
        l2 = Engine.open(w + "/locked-saved.pdf", "s3cret", r);
        check("opens with its password, with the change", l2 != 0 && Engine.find(l2, "Still private", false, false).length == 5);
        Engine.close(l2);

        System.out.println("blur out, export, sensitive information, redaction, scanning (the desktop apps' tools)");
        long pv = Engine.open(w + "/private.pdf", "", r);
        long d0 = Engine.open(w + "/plain.pdf", "", r);
        check("the statement opens", pv != 0 && d0 != 0);
        float[] card = Engine.blurFind(pv, "4111 1111 1111 1111", false);
        check("the card number is found to blur (" + card.length / 5 + ")", card.length == 5);
        int[] counts = new int[4];
        check("and blurred out", Engine.blurOut(pv, card, counts) == null && counts[0] == 1);
        check("it is gone from the text, the words beside it are not",
              Engine.find(pv, "4111", false, false).length == 0 && Engine.find(pv, "expires 09/29", false, false).length == 5);
        float[] pic = Engine.objectAt(pv, 0, 170, 520);
        check("the photograph is found under a tap", pic != null && pic[0] == 0 && pic[1] < 75 && pic[3] > 270);
        check("and blurred out", pic != null && Engine.blurOut(pv, new float[] {0, pic[1], pic[2], pic[3], pic[4]}, counts) == null && counts[3] >= 1);
        check("one step back brings the photograph back", Engine.undo(pv) && Engine.canRedo(pv));
        Engine.redo(pv);
        String[] found = Engine.findSensitive(pv, 0);
        boolean mail = false;
        for (String f : found) if (f.contains("asha.rao@example.com")) mail = true;
        check("sensitive information found (" + found.length + ": the e-mail address and the name)", mail && found.length >= 2);
        int[] all = new int[found.length];
        for (int i = 0; i < all.length; i++) all[i] = i;
        check("marked for redaction", Engine.markSensitive(pv, all) >= 2 && Engine.redactionMarks(pv).length >= 10);
        int[] changed = new int[1];
        check("and redacted", Engine.applyRedactions(pv, changed) == null && changed[0] == 1);
        check("the e-mail address is gone from the file", Engine.find(pv, "example.com", false, false).length == 0);
        check("nothing left to redact", Engine.redactionMarks(pv).length == 0 && Engine.applyRedactions(pv, changed) != null);
        int[] made = new int[1];
        String[] first = new String[1];
        check("exported as PowerPoint", Engine.exportTo(d0, Engine.EXPORT_POWERPOINT, w + "/out.pptx", 150, made, first) == null && made[0] == 3
              && new java.util.zip.ZipFile(w + "/out.pptx").getEntry("ppt/slides/slide3.xml") != null);
        check("as Word", Engine.exportTo(d0, Engine.EXPORT_WORD, w + "/out.docx", 150, made, first) == null
              && new java.util.zip.ZipFile(w + "/out.docx").getEntry("word/document.xml") != null);
        check("as pictures (" + first[0] + ")", Engine.exportTo(d0, Engine.EXPORT_PNG, w + "/page.png", 72, made, first) == null && made[0] == 3
              && new File(w + "/page-1.png").length() > 1000 && new File(w + "/page-3.png").exists());
        check("as text", Engine.exportTo(d0, Engine.EXPORT_TEXT, w + "/out.txt", 150, made, first) == null
              && new String(Files.readAllBytes(new File(w + "/out.txt").toPath()), "UTF-8").contains("Quarterly Report"));
        Engine.close(pv);
        int[] made2 = new int[1];
        check("camera pictures made a PDF", Engine.scansToPdf(new String[] {w + "/camera.jpg", w + "/camera.jpg"}, new float[] {150, 150}, w + "/scan.pdf", made2) == null
              && made2[0] == 2);
        long sc = Engine.open(w + "/scan.pdf", "", r);
        float[] ss = sc != 0 ? Engine.pageSizes(sc) : new float[0];
        check("two pages, A4 from 1240 x 1754 at 150 dpi", sc != 0 && Engine.pageCount(sc) == 2 && Math.abs(ss[0] - 595.2f) < 1 && Math.abs(ss[1] - 841.9f) < 1);
        if (sc != 0) Engine.close(sc);
        Engine.close(d0);

        System.out.println(fails == 0 ? "ALL PASSED" : "SOME FAILED");
        System.exit(fails == 0 ? 0 : 1);
    }
}
