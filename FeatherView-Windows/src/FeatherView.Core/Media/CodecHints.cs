namespace FeatherView.Core.Media;

/// <summary>Which free Microsoft Store extension makes Windows able to open a picture type that is not built in.</summary>
public static class CodecHints
{
    public sealed record Hint(string Name, string StoreUri, string Formats);

    private static readonly Hint Heif = new("HEIF Image Extensions", "ms-windows-store://pdp/?ProductId=9PMMSR1CGPWG", "HEIC / HEIF (iPhone photos)");
    private static readonly Hint Av1 = new("AV1 Video Extension", "ms-windows-store://pdp/?ProductId=9MVZQVXJBQ9V", "AVIF");
    private static readonly Hint Raw = new("Raw Image Extension", "ms-windows-store://pdp/?ProductId=9NCTDW2W1BH8", "camera RAW (CR2, NEF, ARW, DNG, ORF, RW2...)");
    private static readonly Hint Jxl = new("JPEG XL Image Extension", "ms-windows-store://pdp/?ProductId=9MZPRTH5C0TB", "JPEG XL");

    public static Hint? For(string pathOrExt)
    {
        var ext = pathOrExt.Contains('.') ? Path.GetExtension(pathOrExt) : "." + pathOrExt;
        return ext.ToLowerInvariant() switch
        {
            ".heic" or ".heif" => Heif,
            ".avif" => Av1,
            ".jxl" => Jxl,
            ".cr2" or ".cr3" or ".nef" or ".nrw" or ".arw" or ".sr2" or ".dng" or ".orf" or ".rw2" or ".raf" or ".pef" or ".srw" => Raw,
            _ => null,
        };
    }
}
