namespace FeatherView.Core.Video;

/// <summary>Equalizer presets (like VLC's) turned into ffmpeg audio filter text that libmpv understands.</summary>
public static class AudioEqualizer
{
    public static readonly (string Name, string Label)[] Presets =
    {
        ("flat", "Flat (off)"), ("bass", "Bass boost"), ("treble", "Treble boost"), ("voice", "Voice / dialogue"),
        ("rock", "Rock"), ("pop", "Pop"), ("classical", "Classical"), ("loud", "Loudness"),
    };

    // centre frequency (Hz) -> gain (dB)
    private static readonly Dictionary<string, (int F, double G)[]> Bands = new()
    {
        ["bass"] = new[] { (60, 6.0), (170, 4.0), (310, 2.0) },
        ["treble"] = new[] { (3000, 2.0), (6000, 4.0), (12000, 6.0) },
        ["voice"] = new[] { (170, -3.0), (1000, 3.0), (3000, 4.0), (6000, 1.0) },
        ["rock"] = new[] { (60, 5.0), (170, 3.0), (1000, -2.0), (3000, 3.0), (12000, 5.0) },
        ["pop"] = new[] { (60, -1.0), (310, 2.0), (1000, 4.0), (3000, 2.0), (12000, -1.0) },
        ["classical"] = new[] { (60, 4.0), (310, 2.0), (1000, 0.0), (3000, 3.0), (6000, 4.0) },
        ["loud"] = new[] { (60, 6.0), (170, 3.0), (3000, 2.0), (12000, 5.0) },
    };

    /// <summary>The "equalizer=..." filters for a preset, or null for flat / unknown.</summary>
    public static string? Filters(string? preset)
    {
        if (preset == null || !Bands.TryGetValue(preset, out var b)) return null;
        return string.Join(",", b.Select(x => FormattableString.Invariant($"equalizer=f={x.F}:width_type=o:width=1.5:g={x.G}")));
    }

    /// <summary>Joins the optional loudness boost and equalizer into one mpv "af" value ("" = no filters).</summary>
    public static string BuildAf(bool loudnessBoost, string? eqPreset)
    {
        var parts = new List<string>();
        if (Filters(eqPreset) is { } eq) parts.Add(eq);
        if (loudnessBoost) parts.Add("dynaudnorm=f=200:g=21:p=0.95:m=30:s=12,acompressor=threshold=0.06:ratio=6:attack=10:release=200:makeup=4");
        return parts.Count == 0 ? "" : "lavfi=[" + string.Join(",", parts) + "]";
    }
}
