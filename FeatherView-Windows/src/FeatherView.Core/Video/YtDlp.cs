using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Updates;

namespace FeatherView.Core.Video;

/// <summary>What yt-dlp found for a web address: the direct stream(s) to play and the headers the site wants.</summary>
public sealed record StreamInfo(string Title, double Duration, string VideoUrl, string? AudioUrl, IReadOnlyDictionary<string, string> Headers, bool IsLive, string PageUrl);

public sealed class YtDlpException : Exception { public YtDlpException(string m) : base(m) { } }

/// <summary>
/// Plays videos from web pages (YouTube, Vimeo, Facebook, Instagram, thousands of other sites) by asking the open-source program yt-dlp for the direct
/// stream address, which the video engine then plays. Nothing is downloaded to disk, and nothing is contacted until the user enters an address.
/// DRM-protected videos and videos you are not allowed to watch cannot be played.
/// </summary>
public static class YtDlp
{
    public static string ToolsDir(string localAppData) => System.IO.Path.Combine(localAppData, "FeatherView", "tools");
    private static string ExeName => OperatingSystem.IsWindows() ? "yt-dlp.exe" : "yt-dlp";

    public static string? Find(string appDirectory, string localAppData)
    {
        foreach (var dir in new[] { System.IO.Path.Combine(appDirectory, "tools"), ToolsDir(localAppData) })
        {
            var p = System.IO.Path.Combine(dir, ExeName);
            if (File.Exists(p)) return p;
        }
        return null;
    }

    /// <summary>Only plain web addresses are accepted (never file:, javascript: or option-looking text).</summary>
    public static bool TryParseUrl(string? text, out Uri url)
    {
        url = null!;
        var t = (text ?? "").Trim().Trim('"');
        if (t.Length == 0 || t.Length > 4096 || t.StartsWith('-')) return false;
        if (!t.Contains("://") && t.Contains('.') && !t.Contains(' ')) t = "https://" + t;       // "youtube.com/watch?v=..." typed without https://
        if (!Uri.TryCreate(t, UriKind.Absolute, out var u) || (u.Scheme != Uri.UriSchemeHttps && u.Scheme != Uri.UriSchemeHttp) || string.IsNullOrEmpty(u.Host)) return false;
        url = u; return true;
    }

    /// <summary>Addresses that point straight at a media file or playlist need no helper program.</summary>
    public static bool IsDirectMedia(Uri url)
    {
        var path = url.AbsolutePath.ToLowerInvariant();
        return new[] { ".mp4", ".m4v", ".mov", ".mkv", ".webm", ".avi", ".wmv", ".mpg", ".mpeg", ".ts", ".m3u8", ".mpd", ".mp3", ".m4a", ".flac", ".ogg", ".opus", ".wav" }.Any(path.EndsWith);
    }

    public static string FormatSelector(int maxHeight) =>
        maxHeight <= 0 ? "ba/b" : $"bv*[height<=?{maxHeight}]+ba/b[height<=?{maxHeight}]/best";

    public static string[] Args(string url, int maxHeight) =>
        new[] { "-j", "--no-playlist", "--no-warnings", "--no-progress", "-f", FormatSelector(maxHeight), "--socket-timeout", "20", "--", url };

    /// <summary>Reads the JSON that "yt-dlp -j" prints (pure, unit tested).</summary>
    public static StreamInfo ParseJson(string json, string pageUrl)
    {
        using var doc = JsonDocument.Parse(json);
        var root = doc.RootElement;
        string title = root.TryGetProperty("title", out var t) ? t.GetString() ?? "Web video" : "Web video";
        double dur = root.TryGetProperty("duration", out var d) && d.ValueKind == JsonValueKind.Number ? d.GetDouble() : 0;
        bool live = root.TryGetProperty("is_live", out var l) && l.ValueKind == JsonValueKind.True;
        string? video = null, audio = null; var headers = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

        void TakeHeaders(JsonElement e)
        {
            if (e.TryGetProperty("http_headers", out var h) && h.ValueKind == JsonValueKind.Object)
                foreach (var p in h.EnumerateObject()) if (p.Value.ValueKind == JsonValueKind.String) headers[p.Name] = p.Value.GetString()!;
        }

        if (root.TryGetProperty("requested_formats", out var rf) && rf.ValueKind == JsonValueKind.Array && rf.GetArrayLength() > 0)
        {
            foreach (var f in rf.EnumerateArray())
            {
                var url = f.TryGetProperty("url", out var u) ? u.GetString() : null;
                if (string.IsNullOrEmpty(url)) continue;
                bool hasV = f.TryGetProperty("vcodec", out var vc) && vc.GetString() is { } vs && vs != "none";
                bool hasA = f.TryGetProperty("acodec", out var ac) && ac.GetString() is { } a2 && a2 != "none";
                if (hasV && video == null) { video = url; TakeHeaders(f); }
                else if (hasA && !hasV && audio == null) { audio = url; if (headers.Count == 0) TakeHeaders(f); }
            }
        }
        if (video == null && root.TryGetProperty("url", out var top) && top.GetString() is { Length: > 0 } tu) { video = tu; TakeHeaders(root); }
        if (video == null) throw new YtDlpException("No playable stream was found for this address.");
        if (headers.Count == 0) TakeHeaders(root);
        return new StreamInfo(title, dur, video, audio, headers, live, pageUrl);
    }

    public static async Task<StreamInfo> ResolveAsync(string ytdlpPath, Uri url, int maxHeight, CancellationToken ct = default)
    {
        var psi = new ProcessStartInfo(ytdlpPath) { RedirectStandardOutput = true, RedirectStandardError = true, UseShellExecute = false, CreateNoWindow = true, StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8 };
        foreach (var a in Args(url.AbsoluteUri, maxHeight)) psi.ArgumentList.Add(a);
        using var p = new Process { StartInfo = psi };
        try { p.Start(); } catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException) { throw new YtDlpException("The web video helper could not be started."); }
        var err = p.StandardError.ReadToEndAsync(ct);
        var outTask = p.StandardOutput.ReadToEndAsync(ct);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct); timeout.CancelAfter(TimeSpan.FromSeconds(90));
        using var reg = timeout.Token.Register(() => { try { if (!p.HasExited) p.Kill(entireProcessTree: true); } catch { } });
        try { await p.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
        catch (OperationCanceledException) { if (ct.IsCancellationRequested) throw; throw new YtDlpException("The site took too long to answer."); }
        var stdout = await outTask.ConfigureAwait(false); var stderr = await err.ConfigureAwait(false);
        if (p.ExitCode != 0 || string.IsNullOrWhiteSpace(stdout)) throw new YtDlpException(FriendlyError(stderr));
        var firstLine = stdout.Split('\n', StringSplitOptions.RemoveEmptyEntries)[0];
        try { return ParseJson(firstLine, url.AbsoluteUri); }
        catch (JsonException) { throw new YtDlpException("The site answered in a way that could not be understood. Updating the web video support may help."); }
    }

    /// <summary>A short, readable reason from yt-dlp's message.</summary>
    public static string FriendlyError(string stderr)
    {
        var last = stderr.Split('\n', StringSplitOptions.RemoveEmptyEntries).LastOrDefault(l => l.Contains("ERROR", StringComparison.OrdinalIgnoreCase)) ?? stderr.Trim();
        var s = last.Replace("ERROR:", "").Trim();
        if (s.Contains("Sign in", StringComparison.OrdinalIgnoreCase) || s.Contains("login", StringComparison.OrdinalIgnoreCase) || s.Contains("private", StringComparison.OrdinalIgnoreCase)) return "This video needs you to be signed in, or it is private, so it cannot be played here.";
        if (s.Contains("DRM", StringComparison.OrdinalIgnoreCase)) return "This video is copy-protected (DRM) and cannot be played here.";
        if (s.Contains("Unsupported URL", StringComparison.OrdinalIgnoreCase)) return "This address is not a video page that can be played.";
        if (s.Contains("not available", StringComparison.OrdinalIgnoreCase) || s.Contains("unavailable", StringComparison.OrdinalIgnoreCase)) return "This video is not available (removed, private or blocked in your region).";
        return s.Length == 0 ? "The video could not be found." : (s.Length > 200 ? s[..200] + "..." : s);
    }

    // ---- download of the helper program itself (from the project's own release page, checked against its published SHA-256 list) ----
    public static readonly Uri ExeUrl = new("https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe");
    public static readonly Uri SumsUrl = new("https://github.com/yt-dlp/yt-dlp/releases/latest/download/SHA2-256SUMS");

    public static string? ExpectedHash(string sumsText, string fileName)
    {
        foreach (var line in sumsText.Split('\n'))
        {
            var parts = line.Trim().Split(new[] { ' ', '\t', '*' }, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length >= 2 && parts[1].Equals(fileName, StringComparison.OrdinalIgnoreCase) && parts[0].Length == 64) return parts[0];
        }
        return null;
    }

    public static async Task<string> InstallAsync(HttpClient http, string localAppData, IProgress<double>? progress = null, CancellationToken ct = default, ILog? log = null)
    {
        var hosts = UpdateService.DefaultHosts;
        void Ensure(Uri u) { if (u.Scheme != Uri.UriSchemeHttps || !hosts.Contains(u.Host)) throw new YtDlpException("The download address is not on the trusted list."); }
        Ensure(ExeUrl); Ensure(SumsUrl);
        try
        {
            string sums = await http.GetStringAsync(SumsUrl, ct).ConfigureAwait(false);
            var expected = ExpectedHash(sums, "yt-dlp.exe") ?? throw new YtDlpException("The download list has no fingerprint for the helper program.");
            var dir = ToolsDir(localAppData); Directory.CreateDirectory(dir);
            var tmp = System.IO.Path.Combine(dir, "yt-dlp.exe." + Guid.NewGuid().ToString("N") + ".tmp");
            try
            {
                using (var resp = await http.GetAsync(ExeUrl, HttpCompletionOption.ResponseHeadersRead, ct).ConfigureAwait(false))
                {
                    resp.EnsureSuccessStatusCode();
                    Ensure(resp.RequestMessage?.RequestUri ?? ExeUrl);
                    long total = resp.Content.Headers.ContentLength ?? -1;
                    await using var src = await resp.Content.ReadAsStreamAsync(ct).ConfigureAwait(false);
                    await using var dst = File.Create(tmp);
                    var buf = new byte[81920]; long done = 0; int n;
                    while ((n = await src.ReadAsync(buf, ct).ConfigureAwait(false)) > 0) { await dst.WriteAsync(buf.AsMemory(0, n), ct).ConfigureAwait(false); done += n; if (total > 0) progress?.Report((double)done / total); }
                }
                string actual; using (var fs = File.OpenRead(tmp)) actual = Convert.ToHexString(SHA256.HashData(fs));
                if (!actual.Equals(expected, StringComparison.OrdinalIgnoreCase)) throw new YtDlpException("The downloaded file failed its integrity check and was discarded.");
                var dest = System.IO.Path.Combine(dir, ExeName);
                File.Move(tmp, dest, true);
                return dest;
            }
            finally { try { if (File.Exists(tmp)) File.Delete(tmp); } catch { } }
        }
        catch (YtDlpException) { throw; }
        catch (OperationCanceledException) { throw; }
        catch (Exception ex) { (log ?? NullLog.Instance).Warn($"yt-dlp download failed ({ex.GetType().Name})."); throw new YtDlpException("The web video helper could not be downloaded."); }
    }
}
