using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace FeatherView.Services;

public enum ExportFormat { Jpeg, Png }

/// <summary>Writes resized / converted COPIES of pictures. The originals are only read. Metadata (camera data, GPS location) is not copied into the new files.</summary>
public static class ImageExport
{
    public static string UniquePath(string folder, string baseName, string ext)
    {
        foreach (var c in Path.GetInvalidFileNameChars()) baseName = baseName.Replace(c, '_');
        var p = Path.Combine(folder, baseName + ext);
        for (int i = 2; File.Exists(p); i++) p = Path.Combine(folder, $"{baseName} ({i}){ext}");
        return p;
    }

    /// <summary>Size after limiting the longer side to <paramref name="maxEdge"/> pixels (0 = keep). Never enlarges.</summary>
    public static (int W, int H) TargetSize(int w, int h, int maxEdge)
    {
        if (maxEdge <= 0 || Math.Max(w, h) <= maxEdge) return (w, h);
        double s = (double)maxEdge / Math.Max(w, h);
        return (Math.Max(1, (int)Math.Round(w * s)), Math.Max(1, (int)Math.Round(h * s)));
    }

    /// <summary>Saves the chosen part of a picture (after the chosen quarter turns) as a NEW file next to the original. Camera data and GPS are not copied.</summary>
    public static string ExportCrop(string source, FeatherView.Core.Imaging.CropBox box, int quarterTurns, ExportFormat format, int quality, string destFolder)
    {
        BitmapSource bmp;
        using (var fs = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
        {
            var decoder = BitmapDecoder.Create(fs, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            var frame = decoder.Frames[0];
            bmp = ImageLoader.ApplyOrientation(frame, ExifReader.ReadOrientation(frame));
            if (quarterTurns != 0) bmp = ImageLoader.Transform(bmp, quarterTurns, false);
            bmp.Freeze();
        }
        var (x, y, w, h) = FeatherView.Core.Imaging.CropMath.ToPixels(box, bmp.PixelWidth, bmp.PixelHeight);
        BitmapSource part = new CroppedBitmap(bmp, new Int32Rect(x, y, w, h)); part.Freeze();
        if (format == ExportFormat.Jpeg && part.Format != PixelFormats.Bgr24 && part.Format != PixelFormats.Bgr32)
        {
            var dv = new DrawingVisual();
            using (var dc = dv.RenderOpen()) { dc.DrawRectangle(Brushes.White, null, new Rect(0, 0, w, h)); dc.DrawImage(part, new Rect(0, 0, w, h)); }
            var rtb = new RenderTargetBitmap(w, h, 96, 96, PixelFormats.Pbgra32); rtb.Render(dv);
            part = new FormatConvertedBitmap(rtb, PixelFormats.Bgr24, null, 0); part.Freeze();
        }
        BitmapEncoder enc = format == ExportFormat.Png ? new PngBitmapEncoder() : new JpegBitmapEncoder { QualityLevel = Math.Clamp(quality, 40, 100) };
        enc.Frames.Add(BitmapFrame.Create(part));
        var dest = UniquePath(destFolder, Path.GetFileNameWithoutExtension(source) + " (cropped)", format == ExportFormat.Png ? ".png" : ".jpg");
        using (var o = File.Create(dest)) enc.Save(o);
        return dest;
    }

    public static string Export(string source, string destFolder, ExportFormat format, int maxEdge, int quality, int quarterTurns = 0, bool flip = false, string suffix = "")
    {
        BitmapSource bmp;
        using (var fs = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
        {
            var decoder = BitmapDecoder.Create(fs, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            var frame = decoder.Frames[0];
            bmp = ImageLoader.ApplyOrientation(frame, ExifReader.ReadOrientation(frame));   // keep the picture upright
            bmp.Freeze();
        }
        if (quarterTurns != 0 || flip) { bmp = ImageLoader.Transform(bmp, quarterTurns, flip); bmp.Freeze(); }
        var (w, h) = TargetSize(bmp.PixelWidth, bmp.PixelHeight, maxEdge);
        if (w != bmp.PixelWidth)
        {
            var t = new ScaleTransform((double)w / bmp.PixelWidth, (double)h / bmp.PixelHeight); t.Freeze();
            var scaled = new TransformedBitmap(bmp, t); scaled.Freeze(); bmp = scaled;
        }
        if (format == ExportFormat.Jpeg && bmp.Format.ToString().Contains("a", StringComparison.OrdinalIgnoreCase) && bmp.Format != PixelFormats.Bgr24 && bmp.Format != PixelFormats.Bgr32)
        {
            // JPEG has no transparency: put the picture on white
            var dv = new DrawingVisual();
            using (var dc = dv.RenderOpen()) { dc.DrawRectangle(Brushes.White, null, new Rect(0, 0, bmp.PixelWidth, bmp.PixelHeight)); dc.DrawImage(bmp, new Rect(0, 0, bmp.PixelWidth, bmp.PixelHeight)); }
            var rtb = new RenderTargetBitmap(bmp.PixelWidth, bmp.PixelHeight, 96, 96, PixelFormats.Pbgra32); rtb.Render(dv); rtb.Freeze();
            bmp = new FormatConvertedBitmap(rtb, PixelFormats.Bgr24, null, 0); bmp.Freeze();
        }
        BitmapEncoder enc = format == ExportFormat.Png ? new PngBitmapEncoder() : new JpegBitmapEncoder { QualityLevel = Math.Clamp(quality, 40, 100) };
        enc.Frames.Add(BitmapFrame.Create(bmp));            // no metadata is passed on
        Directory.CreateDirectory(destFolder);
        var dest = UniquePath(destFolder, Path.GetFileNameWithoutExtension(source) + suffix, format == ExportFormat.Png ? ".png" : ".jpg");
        using (var o = File.Create(dest)) enc.Save(o);
        return dest;
    }
}
