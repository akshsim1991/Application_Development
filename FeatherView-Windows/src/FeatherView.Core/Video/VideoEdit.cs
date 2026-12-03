using System.Globalization;
using FeatherView.Core.Imaging;

namespace FeatherView.Core.Video;

/// <summary>One marked part of a video: from <see cref="Start"/> to <see cref="End"/> in seconds.</summary>
public readonly record struct Segment(double Start, double End)
{
    public double Length => End - Start;
}

/// <summary>The list of marked parts: tidying (sorted, no overlaps, inside the video) and turning "remove these" into "keep the rest". Pure logic, unit tested.</summary>
public static class Segments
{
    public const double MinLength = 0.1;

    /// <summary>Clamps every part into [0, duration] (when the duration is known), drops tiny ones, sorts, and merges parts that touch or overlap.</summary>
    public static List<Segment> Normalize(IEnumerable<Segment> parts, double duration = 0)
    {
        var list = new List<Segment>();
        foreach (var p in parts)
        {
            double s = Math.Max(0, Math.Min(p.Start, p.End)), e = Math.Max(p.Start, p.End);
            if (duration > 0) { s = Math.Min(s, duration); e = Math.Min(e, duration); }
            if (e - s >= MinLength) list.Add(new Segment(s, e));
        }
        list.Sort((a, b) => a.Start.CompareTo(b.Start));
        var merged = new List<Segment>();
        foreach (var p in list)
        {
            if (merged.Count > 0 && p.Start <= merged[^1].End + 1e-6) merged[^1] = merged[^1] with { End = Math.Max(merged[^1].End, p.End) };
            else merged.Add(p);
        }
        return merged;
    }

    /// <summary>The parts that remain when <paramref name="removed"/> are cut out of a video of the given length.</summary>
    public static List<Segment> Invert(IEnumerable<Segment> removed, double duration)
    {
        var gone = Normalize(removed, duration);
        var keep = new List<Segment>(); double pos = 0;
        foreach (var g in gone)
        {
            if (g.Start - pos >= MinLength) keep.Add(new Segment(pos, g.Start));
            pos = Math.Max(pos, g.End);
        }
        if (duration - pos >= MinLength) keep.Add(new Segment(pos, duration));
        return keep;
    }

    public static double Total(IEnumerable<Segment> parts) => parts.Sum(p => p.Length);
}

public sealed record EditResult(bool Success, IReadOnlyList<string> Outputs, string? Error, bool Cancelled = false);

/// <summary>Trim (one or several parts) and crop of a video with ffmpeg. Always writes NEW files.</summary>
public sealed class VideoEdit
{
    private readonly string _ffmpeg;
    public VideoEdit(string ffmpegPath) { _ffmpeg = ffmpegPath; }

    private static string T(double seconds) => seconds.ToString("0.###", CultureInfo.InvariantCulture);

    /// <summary>The ffmpeg crop filter for a crop box on a picture of the given size. Sizes are made even (video encoders need that).</summary>
    public static string CropFilter(CropBox box, int width, int height)
    {
        var (x, y, w, h) = CropMath.ToPixels(box, Math.Max(2, width), Math.Max(2, height));
        w = Math.Max(2, w / 2 * 2); h = Math.Max(2, h / 2 * 2);
        x = Math.Min(x / 2 * 2, Math.Max(0, width - w)); y = Math.Min(y / 2 * 2, Math.Max(0, height - h));
        return $"crop={w}:{h}:{x}:{y}";
    }

    private static readonly string[] Encode = { "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "192k" };

    /// <summary>Several parts joined into one file (re-encoded), with an optional crop applied to the picture.</summary>
    public static string[] JoinArgs(string input, string output, IReadOnlyList<Segment> parts, string? cropFilter, bool hasAudio)
    {
        var g = new System.Text.StringBuilder();
        for (int i = 0; i < parts.Count; i++)
        {
            g.Append($"[0:v]trim=start={T(parts[i].Start)}:end={T(parts[i].End)},setpts=PTS-STARTPTS{(cropFilter != null ? "," + cropFilter : "")}[v{i}];");
            if (hasAudio) g.Append($"[0:a]atrim=start={T(parts[i].Start)}:end={T(parts[i].End)},asetpts=PTS-STARTPTS[a{i}];");
        }
        for (int i = 0; i < parts.Count; i++) g.Append(hasAudio ? $"[v{i}][a{i}]" : $"[v{i}]");
        g.Append($"concat=n={parts.Count}:v=1:a={(hasAudio ? 1 : 0)}[v]{(hasAudio ? "[a]" : "")}");
        var a = new List<string> { "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1", "-n", "-i", input, "-filter_complex", g.ToString(), "-map", "[v]" };
        if (hasAudio) { a.Add("-map"); a.Add("[a]"); }
        a.AddRange(hasAudio ? Encode : Encode.Take(8));
        a.AddRange(new[] { "-movflags", "+faststart", output });
        return a.ToArray();
    }

    /// <summary>Runs the edit. Separate: one new file per part. Joined: one file with all parts one after another. A crop forces re-encoding.</summary>
    public async Task<EditResult> RunAsync(string input, string folder, string baseName, IReadOnlyList<Segment> parts, bool joined, bool fastCopy,
        string? cropFilter, bool hasAudio, IProgress<double>? progress = null, CancellationToken ct = default)
    {
        if (parts.Count == 0) return new EditResult(false, Array.Empty<string>(), "Mark at least one part first.");
        var outputs = new List<string>();
        double total = Math.Max(0.1, Segments.Total(parts)), done = 0;
        string suffix = cropFilter != null && parts.Count == 1 ? "cropped" : "edit";
        if (joined && parts.Count > 1)
        {
            var output = VideoMerger.UniqueOutput(folder, $"{baseName} ({suffix})", ".mp4");
            var r = await VideoMerger.RunFfmpegAsync(_ffmpeg, JoinArgs(input, output, parts, cropFilter, hasAudio), total, progress, ct).ConfigureAwait(false);
            if (r.Ok && File.Exists(output)) { progress?.Report(1); return new EditResult(true, new[] { output }, null); }
            VideoMerger.TryDelete(output);
            return r.Cancelled ? new EditResult(false, outputs, null, true) : new EditResult(false, outputs, r.Error ?? "ffmpeg did not produce a file.");
        }
        for (int i = 0; i < parts.Count; i++)
        {
            var p = parts[i];
            var name = parts.Count == 1 ? $"{baseName} ({suffix})" : $"{baseName} (part {i + 1})";
            var output = VideoMerger.UniqueOutput(folder, name, ".mp4");
            double before = done;
            var sub = progress == null ? null : new Progress<double>(v => progress.Report(Math.Min(1, (before + v * p.Length) / total)));
            var r = await VideoMerger.RunFfmpegAsync(_ffmpeg, VideoTools.TrimArgs(input, output, p.Start, p.End, fastCopy && cropFilter == null, cropFilter), p.Length, sub, ct).ConfigureAwait(false);
            done += p.Length;
            if (r.Ok && File.Exists(output)) { outputs.Add(output); continue; }
            VideoMerger.TryDelete(output);
            return r.Cancelled ? new EditResult(false, outputs, null, true) : new EditResult(false, outputs, r.Error ?? "ffmpeg did not produce a file.");
        }
        progress?.Report(1);
        return new EditResult(true, outputs, null);
    }
}
