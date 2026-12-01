using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using FeatherView.Core.Media;

namespace FeatherView.Services;

/// <summary>A 64-bit "looks like" fingerprint of a picture (9x8 grey pixels compared with their right neighbour). Similar pictures give fingerprints that differ in only a few bits.</summary>
public static class ImageHash
{
    public static ulong? Compute(string path)
    {
        try
        {
            using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 65536, FileOptions.SequentialScan);
            var bi = new BitmapImage();
            bi.BeginInit();
            bi.StreamSource = fs; bi.CacheOption = BitmapCacheOption.OnLoad; bi.CreateOptions = BitmapCreateOptions.IgnoreColorProfile;
            bi.DecodePixelWidth = 9; bi.DecodePixelHeight = 8;               // both set: the picture is squeezed to 9x8 whatever its shape
            bi.EndInit(); bi.Freeze();
            var grey = new FormatConvertedBitmap(bi, PixelFormats.Gray8, null, 0);
            var px = new byte[72]; int stride = (grey.PixelWidth * 8 + 7) / 8;
            var all = new byte[stride * grey.PixelHeight];
            grey.CopyPixels(all, stride, 0);
            for (int y = 0; y < 8; y++) for (int x = 0; x < 9; x++) px[y * 9 + x] = all[Math.Min(y, grey.PixelHeight - 1) * stride + Math.Min(x, grey.PixelWidth - 1)];
            return DuplicateFinder.DifferenceHash(px);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException or InvalidOperationException or System.Runtime.InteropServices.COMException or ArgumentException) { return null; }
    }
}
