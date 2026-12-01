namespace FeatherView.Core.Video;

/// <summary>The part of the source picture to keep, in source pixels.</summary>
public sealed record CropRect(int X, int Y, int Width, int Height, int SourceWidth, int SourceHeight)
{
    public double Aspect => Height == 0 ? 0 : (double)Width / Height;
}

/// <summary>Finds black bars that are part of the video picture itself (for example a 2.39:1 film stored inside a 16:9 frame).</summary>
public static class BlackBars
{
    /// <summary>
    /// Looks at one grey frame. A row or column counts as "black" when at most 0.5 % of its pixels are brighter than <paramref name="threshold"/>.
    /// Returns null when there are no bars worth removing (under 2 % of the picture) or when the frame is too dark to decide (the picture would shrink below
    /// <paramref name="minContent"/> of its size): a dark scene must not be mistaken for bars.
    /// </summary>
    public static CropRect? Detect(byte[] gray, int width, int height, int threshold = 24, double minContent = 0.5)
    {
        if (width < 16 || height < 16 || gray.Length < width * height) return null;
        bool RowBlack(int y) { int bright = 0, limit = Math.Max(1, width / 200); for (int x = 0; x < width; x++) if (gray[y * width + x] > threshold && ++bright > limit) return false; return true; }
        int top = 0; while (top < height && RowBlack(top)) top++;
        if (top >= height) return null;                                   // all black
        int bottom = height - 1; while (bottom > top && RowBlack(bottom)) bottom--;
        bool ColBlack(int x) { int bright = 0, limit = Math.Max(1, (bottom - top + 1) / 200); for (int y = top; y <= bottom; y++) if (gray[y * width + x] > threshold && ++bright > limit) return false; return true; }
        int left = 0; while (left < width && ColBlack(left)) left++;
        int right = width - 1; while (right > left && ColBlack(right)) right--;
        int cw = right - left + 1, ch = bottom - top + 1;
        // cut to even numbers (video filters prefer them), never beyond the content
        cw &= ~1; ch &= ~1; left &= ~1; top &= ~1;
        if (cw < 16 || ch < 16) return null;
        double removed = 1.0 - (double)(cw * ch) / (width * height);
        if (removed < 0.02) return null;                                  // nothing to remove
        if ((double)(cw * ch) / (width * height) < minContent) return null;
        return new CropRect(left, top, cw, ch, width, height);
    }
}
