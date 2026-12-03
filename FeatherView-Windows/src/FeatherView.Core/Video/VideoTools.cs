using System.Globalization;

namespace FeatherView.Core.Video;

/// <summary>Small jobs on one video with ffmpeg: cut a part out, take the sound, make an animated GIF. Always writes a NEW file; the video is only read.</summary>
public sealed class VideoTools
{
    private readonly string _ffmpeg;
    public VideoTools(string ffmpegPath) { _ffmpeg = ffmpegPath; }

    private static string T(double seconds) => seconds.ToString("0.###", CultureInfo.InvariantCulture);

    // ---------- argument builders (unit tested) ----------

    /// <summary>Cut [start, end]. copy = no re-encoding (instant, but the start snaps to the nearest earlier key frame); otherwise frame-exact re-encode.</summary>
    public static string[] TrimArgs(string input, string output, double start, double end, bool copy, string? cropFilter = null)
    {
        var a = new List<string> { "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1", "-n", "-ss", T(start), "-i", input, "-t", T(end - start) };
        if (copy && cropFilter == null) a.AddRange(new[] { "-map", "0:v:0?", "-map", "0:a?", "-c", "copy", "-avoid_negative_ts", "make_zero" });
        else a.AddRange(new[] { "-map", "0:v:0?", "-map", "0:a?" }.Concat(cropFilter != null ? new[] { "-vf", cropFilter } : Array.Empty<string>()).Concat(new[] { "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "192k" }));
        a.AddRange(new[] { "-movflags", "+faststart", output });
        return a.ToArray();
    }

    /// <summary>"copy" keeps the original sound track untouched (.m4a / .mka); "mp3" converts to MP3.</summary>
    public static string[] ExtractAudioArgs(string input, string output, bool mp3) =>
        mp3 ? new[] { "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1", "-n", "-i", input, "-vn", "-map", "0:a:0", "-c:a", "libmp3lame", "-q:a", "2", output }
            : new[] { "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1", "-n", "-i", input, "-vn", "-map", "0:a:0", "-c:a", "copy", output };

    public static string[] GifArgs(string input, string output, double start, double duration, int width, int fps) => new[]
    {
        "-hide_banner", "-loglevel", "error", "-nostats", "-progress", "pipe:1", "-n", "-ss", T(start), "-t", T(duration), "-i", input,
        "-vf", $"fps={Math.Clamp(fps, 1, 30)},scale={Math.Clamp(width, 80, 1920)}:-1:flags=lanczos,split[s0][s1];[s0]palettegen=stats_mode=diff[p];[s1][p]paletteuse=dither=bayer:bayer_scale=5",
        "-loop", "0", output,
    };

    // ---------- running ----------

    public async Task<MergeResult> TrimAsync(string input, string output, double start, double end, bool copy, IProgress<double>? progress = null, CancellationToken ct = default)
    {
        if (end <= start) return new MergeResult(false, output, "The end must be after the start.", !copy);
        return await Run(TrimArgs(input, output, start, end, copy), output, end - start, progress, ct, !copy);
    }

    public Task<MergeResult> ExtractAudioAsync(string input, string output, bool mp3, IProgress<double>? progress = null, CancellationToken ct = default) =>
        Run(ExtractAudioArgs(input, output, mp3), output, 0, progress, ct, mp3);

    public Task<MergeResult> MakeGifAsync(string input, string output, double start, double duration, int width, int fps, IProgress<double>? progress = null, CancellationToken ct = default) =>
        Run(GifArgs(input, output, start, duration, width, fps), output, duration, progress, ct, true);

    private async Task<MergeResult> Run(string[] args, string output, double total, IProgress<double>? progress, CancellationToken ct, bool reencoded)
    {
        if (File.Exists(output)) return new MergeResult(false, output, "The output file already exists.", reencoded);
        var r = await VideoMerger.RunFfmpegAsync(_ffmpeg, args, total > 0 ? total : 1, total > 0 ? progress : null, ct).ConfigureAwait(false);
        if (r.Ok && File.Exists(output)) { progress?.Report(1); return new MergeResult(true, output, null, reencoded); }
        VideoMerger.TryDelete(output);
        return r.Cancelled ? new MergeResult(false, output, null, reencoded, true) : new MergeResult(false, output, r.Error ?? "ffmpeg did not produce a file.", reencoded);
    }
}

/// <summary>One preview picture from a video (for the thumbnails that follow the mouse on the seek bar). Needs ffmpeg.</summary>
public static class FramePreview
{
    public static string[] Args(string input, double seconds, int width) => new[]
    {
        "-hide_banner", "-loglevel", "error", "-nostdin", "-ss", seconds.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture), "-i", input,
        "-frames:v", "1", "-an", "-sn", "-vf", $"scale={Math.Clamp(width, 64, 640)}:-2", "-q:v", "5", "-f", "image2pipe", "-vcodec", "mjpeg", "pipe:1",
    };

    /// <summary>JPEG bytes of the frame at <paramref name="seconds"/>, or null when it could not be made. At most a few seconds are spent.</summary>
    public static async Task<byte[]?> ExtractAsync(string ffmpeg, string input, double seconds, int width, CancellationToken ct = default)
    {
        var psi = new System.Diagnostics.ProcessStartInfo(ffmpeg) { RedirectStandardOutput = true, RedirectStandardError = true, UseShellExecute = false, CreateNoWindow = true };
        foreach (var a in Args(input, Math.Max(0, seconds), width)) psi.ArgumentList.Add(a);
        using var p = new System.Diagnostics.Process { StartInfo = psi };
        try { p.Start(); } catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException) { return null; }
        _ = p.StandardError.ReadToEndAsync();                                 // drain so ffmpeg never blocks
        using var reg = ct.Register(() => { try { if (!p.HasExited) p.Kill(); } catch { } });
        using var ms = new MemoryStream();
        try
        {
            await p.StandardOutput.BaseStream.CopyToAsync(ms, ct).ConfigureAwait(false);
            await p.WaitForExitAsync(ct).ConfigureAwait(false);
        }
        catch (OperationCanceledException) { return null; }
        return p.ExitCode == 0 && ms.Length > 100 ? ms.ToArray() : null;
    }
}
