using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using FeatherView.Core.Video;

namespace FeatherView.Services;

/// <summary>Reads a saved frame and finds black bars that are part of the picture.</summary>
public static class BarScanner
{
    public static CropRect? FromFile(string path)
    {
        try
        {
            using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            var dec = BitmapDecoder.Create(fs, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            var grey = new FormatConvertedBitmap(dec.Frames[0], PixelFormats.Gray8, null, 0);
            int w = grey.PixelWidth, h = grey.PixelHeight, stride = w;
            var px = new byte[stride * h];
            grey.CopyPixels(px, stride, 0);
            return BlackBars.Detect(px, w, h);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException or InvalidOperationException or System.Runtime.InteropServices.COMException) { return null; }
    }
}
