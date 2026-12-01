namespace FeatherView.Core.Imaging;

/// <summary>A crop rectangle as fractions of the picture (0..1), so it does not depend on how large the picture is shown.</summary>
public readonly record struct CropBox(double X, double Y, double W, double H)
{
    public double Right => X + W;
    public double Bottom => Y + H;
}

/// <summary>Crop rectangle arithmetic for the crop editor: moving, resizing by an edge or corner, and fixed shapes (1:1, 16:9 ...). Pure maths, unit tested.</summary>
public static class CropMath
{
    public const double MinSize = 0.02;          // never smaller than 2 % of the picture

    public static CropBox Full => new(0, 0, 1, 1);

    public static CropBox Clamp(CropBox b)
    {
        double w = Math.Clamp(b.W, MinSize, 1), h = Math.Clamp(b.H, MinSize, 1);
        return new CropBox(Math.Clamp(b.X, 0, 1 - w), Math.Clamp(b.Y, 0, 1 - h), w, h);
    }

    public static CropBox Move(CropBox b, double dx, double dy) => Clamp(b with { X = b.X + dx, Y = b.Y + dy });

    /// <summary>
    /// The largest rectangle of the given shape (<paramref name="aspect"/> = width / height in PIXELS) that fits inside <paramref name="b"/> and shares its centre.
    /// <paramref name="imageW"/> and <paramref name="imageH"/> turn the fractions into pixels.
    /// </summary>
    public static CropBox WithAspect(CropBox b, double aspect, double imageW, double imageH)
    {
        if (aspect <= 0 || imageW <= 0 || imageH <= 0) return b;
        double pw = b.W * imageW, ph = b.H * imageH;
        if (pw / ph > aspect) pw = ph * aspect; else ph = pw / aspect;
        double w = pw / imageW, h = ph / imageH;
        return Clamp(new CropBox(b.X + (b.W - w) / 2, b.Y + (b.H - h) / 2, w, h));
    }

    /// <summary>Drags an edge or corner. <paramref name="handle"/> is a combination of "L", "R", "T", "B" (for example "TL" or "R"). With an aspect the shape is kept.</summary>
    public static CropBox Resize(CropBox b, string handle, double dx, double dy, double? aspect = null, double imageW = 1, double imageH = 1)
    {
        double l = b.X, t = b.Y, r = b.Right, bt = b.Bottom;
        if (handle.Contains('L')) l = Math.Clamp(l + dx, 0, r - MinSize);
        if (handle.Contains('R')) r = Math.Clamp(r + dx, l + MinSize, 1);
        if (handle.Contains('T')) t = Math.Clamp(t + dy, 0, bt - MinSize);
        if (handle.Contains('B')) bt = Math.Clamp(bt + dy, t + MinSize, 1);
        var nb = new CropBox(l, t, r - l, bt - t);
        if (aspect is not double a || a <= 0) return nb;

        // keep the shape: the dragged side decides the size, the opposite side stays where it is
        double w = nb.W * imageW, h = nb.H * imageH;
        bool horizontal = handle is "L" or "R" || (handle.Length == 2 && Math.Abs(dx * imageW) >= Math.Abs(dy * imageH));
        if (horizontal) h = w / a; else w = h * a;
        double nw = w / imageW, nh = h / imageH;
        double x = handle.Contains('L') ? b.Right - nw : b.X;
        double y = handle.Contains('T') ? b.Bottom - nh : b.Y;
        if (handle is "L" or "R") y = b.Y + (b.H - nh) / 2;           // an edge in the middle grows or shrinks around the centre line
        if (handle is "T" or "B") x = b.X + (b.W - nw) / 2;
        var res = new CropBox(x, y, nw, nh);
        if (res.X < 0 || res.Y < 0 || res.Right > 1.0000001 || res.Bottom > 1.0000001 || res.W < MinSize || res.H < MinSize) return b;   // would leave the picture: ignore this step
        return res;
    }

    /// <summary>The rectangle in pixels of the picture, even-sized and inside it.</summary>
    public static (int X, int Y, int W, int H) ToPixels(CropBox b, int imageW, int imageH)
    {
        int x = Math.Clamp((int)Math.Round(b.X * imageW), 0, imageW - 1), y = Math.Clamp((int)Math.Round(b.Y * imageH), 0, imageH - 1);
        int w = Math.Clamp((int)Math.Round(b.W * imageW), 1, imageW - x), h = Math.Clamp((int)Math.Round(b.H * imageH), 1, imageH - y);
        return (x, y, w, h);
    }
}
