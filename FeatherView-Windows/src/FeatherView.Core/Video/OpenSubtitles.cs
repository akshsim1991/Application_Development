using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using FeatherView.Core.Infrastructure;

namespace FeatherView.Core.Video;

public sealed record SubtitleResult(string Title, string Language, int Downloads, bool HearingImpaired, bool HashMatch, string Release, long FileId, string FileName);

public sealed class SubtitleServiceException : Exception { public SubtitleServiceException(string m) : base(m) { } }

/// <summary>
/// Subtitle search and download through the OpenSubtitles REST API (https://opensubtitles.stoplight.io). It needs the user's own free API key
/// and account; nothing is sent unless the user opens "Download subtitles". Only a file name or a file fingerprint and a language is sent, never the video.
/// </summary>
public sealed class OpenSubtitlesClient
{
    public const string ApiBase = "https://api.opensubtitles.com/api/v1/";
    private readonly HttpClient _http;
    private readonly string _apiKey, _userAgent;
    private readonly ILog _log;
    private string? _token;

    public OpenSubtitlesClient(HttpClient http, string apiKey, string appVersion, ILog? log = null)
    { _http = http; _apiKey = apiKey.Trim(); _userAgent = "FeatherView v" + appVersion; _log = log ?? NullLog.Instance; }

    // ---------- pure helpers (unit tested) ----------

    /// <summary>The 64-bit "movie hash" used by subtitle sites: file size plus the sum of the first and last 64 KB read as 64-bit numbers.</summary>
    public static string? ComputeHash(string path)
    {
        const int chunk = 65536;
        var fi = new FileInfo(path);
        if (!fi.Exists || fi.Length < chunk * 2) return null;
        ulong hash = (ulong)fi.Length;
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var buf = new byte[chunk];
        foreach (var offset in new[] { 0L, fi.Length - chunk })
        {
            fs.Position = offset;
            int read = 0; while (read < chunk) { int n = fs.Read(buf, read, chunk - read); if (n <= 0) return null; read += n; }
            for (int i = 0; i < chunk; i += 8) hash = unchecked(hash + BitConverter.ToUInt64(buf, i));
        }
        return hash.ToString("x16");
    }

    /// <summary>"The.Movie.2019.1080p.BluRay.x264-GRP.mkv" becomes "The Movie 2019" - a good search text.</summary>
    public static string QueryFromFileName(string fileName)
    {
        var s = Path.GetFileNameWithoutExtension(fileName).Replace('.', ' ').Replace('_', ' ');
        s = Regex.Replace(s, @"[\[\(].*?[\]\)]", " ");
        var m = Regex.Match(s, @"\b(480p|576p|720p|1080p|2160p|4k|bluray|blu-ray|brrip|bdrip|webrip|web-dl|webdl|hdtv|dvdrip|hdrip|x264|x265|h264|h265|hevc|aac|ac3|dts|remux|proper|repack)\b", RegexOptions.IgnoreCase);
        if (m.Success) s = s[..m.Index];
        return Regex.Replace(s, @"\s+", " ").Trim(' ', '-');
    }

    public static List<SubtitleResult> ParseSearch(string json)
    {
        var list = new List<SubtitleResult>();
        using var doc = JsonDocument.Parse(json);
        if (!doc.RootElement.TryGetProperty("data", out var data)) return list;
        foreach (var item in data.EnumerateArray())
        {
            if (!item.TryGetProperty("attributes", out var a)) continue;
            long fileId = 0; string fileName = "";
            if (a.TryGetProperty("files", out var files) && files.GetArrayLength() > 0)
            {
                var f = files[0];
                if (f.TryGetProperty("file_id", out var fid) && fid.TryGetInt64(out var id)) fileId = id;
                if (f.TryGetProperty("file_name", out var fn)) fileName = fn.GetString() ?? "";
            }
            if (fileId == 0) continue;
            string title = "";
            if (a.TryGetProperty("feature_details", out var fd))
            {
                title = fd.TryGetProperty("title", out var t) ? t.GetString() ?? "" : fd.TryGetProperty("movie_name", out var mn) ? mn.GetString() ?? "" : "";
                if (fd.TryGetProperty("year", out var y) && y.ValueKind == JsonValueKind.Number) title += $" ({y.GetInt32()})";
            }
            list.Add(new SubtitleResult(title, a.TryGetProperty("language", out var l) ? l.GetString() ?? "" : "",
                a.TryGetProperty("download_count", out var dc) && dc.TryGetInt32(out var dcv) ? dcv : 0,
                a.TryGetProperty("hearing_impaired", out var hi) && hi.ValueKind == JsonValueKind.True,
                a.TryGetProperty("moviehash_match", out var hm) && hm.ValueKind == JsonValueKind.True,
                a.TryGetProperty("release", out var r) ? r.GetString() ?? "" : "", fileId, fileName));
        }
        return list;
    }

    public static string BuildSearchUrl(string? query, string? movieHash, string languages)
    {
        var parts = new List<string>();
        if (!string.IsNullOrWhiteSpace(movieHash)) parts.Add("moviehash=" + movieHash);
        if (!string.IsNullOrWhiteSpace(query)) parts.Add("query=" + Uri.EscapeDataString(query.Trim().ToLowerInvariant()));
        if (!string.IsNullOrWhiteSpace(languages)) parts.Add("languages=" + Uri.EscapeDataString(string.Join(",", languages.Split(new[] { ',', ';', ' ' }, StringSplitOptions.RemoveEmptyEntries).Select(x => x.Trim().ToLowerInvariant()).OrderBy(x => x))));
        parts.Add("order_by=download_count"); parts.Add("order_direction=desc");
        return ApiBase + "subtitles?" + string.Join("&", parts.OrderBy(p => p, StringComparer.Ordinal));
    }

    // ---------- network ----------

    private HttpRequestMessage Req(HttpMethod m, string url, string? json = null)
    {
        var r = new HttpRequestMessage(m, url);
        r.Headers.Add("Api-Key", _apiKey);
        r.Headers.UserAgent.ParseAdd(_userAgent);
        r.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
        if (_token != null) r.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _token);
        if (json != null) r.Content = new StringContent(json, Encoding.UTF8, "application/json");
        return r;
    }

    private static void EnsureHost(Uri u)
    {
        if (u.Scheme != Uri.UriSchemeHttps) throw new SubtitleServiceException("Subtitles must be fetched over a secure connection.");
        if (!(u.Host.EndsWith(".opensubtitles.com", StringComparison.OrdinalIgnoreCase) || u.Host.Equals("opensubtitles.com", StringComparison.OrdinalIgnoreCase) || u.Host.Equals("dl.opensubtitles.org", StringComparison.OrdinalIgnoreCase)))
            throw new SubtitleServiceException("The subtitle address is not on the trusted list.");
    }

    public async Task<List<SubtitleResult>> SearchAsync(string? query, string? movieHash, string languages, CancellationToken ct = default)
    {
        if (string.IsNullOrWhiteSpace(_apiKey)) throw new SubtitleServiceException("Enter your OpenSubtitles API key first.");
        try
        {
            using var resp = await _http.SendAsync(Req(HttpMethod.Get, BuildSearchUrl(query, movieHash, languages)), ct).ConfigureAwait(false);
            if ((int)resp.StatusCode is 401 or 403) throw new SubtitleServiceException("The API key was not accepted. Check it in the box above.");
            if ((int)resp.StatusCode == 429) throw new SubtitleServiceException("Too many requests. Wait a moment and try again.");
            resp.EnsureSuccessStatusCode();
            return ParseSearch(await resp.Content.ReadAsStringAsync(ct).ConfigureAwait(false));
        }
        catch (SubtitleServiceException) { throw; }
        catch (OperationCanceledException) { throw; }
        catch (Exception ex) { _log.Warn($"Subtitle search failed ({ex.GetType().Name})."); throw new SubtitleServiceException("The subtitle service could not be reached."); }
    }

    public async Task LoginAsync(string user, string password, CancellationToken ct = default)
    {
        try
        {
            var body = JsonSerializer.Serialize(new { username = user, password });
            using var resp = await _http.SendAsync(Req(HttpMethod.Post, ApiBase + "login", body), ct).ConfigureAwait(false);
            if ((int)resp.StatusCode is 401 or 403 or 400) throw new SubtitleServiceException("The user name or password was not accepted.");
            resp.EnsureSuccessStatusCode();
            using var doc = JsonDocument.Parse(await resp.Content.ReadAsStringAsync(ct).ConfigureAwait(false));
            _token = doc.RootElement.TryGetProperty("token", out var t) ? t.GetString() : null;
            if (string.IsNullOrEmpty(_token)) throw new SubtitleServiceException("Login did not return a token.");
        }
        catch (SubtitleServiceException) { throw; }
        catch (OperationCanceledException) { throw; }
        catch (Exception ex) { _log.Warn($"Subtitle login failed ({ex.GetType().Name})."); throw new SubtitleServiceException("The subtitle service could not be reached."); }
    }

    /// <summary>Downloads one subtitle and returns its text (UTF-8).</summary>
    public async Task<string> DownloadAsync(long fileId, CancellationToken ct = default)
    {
        try
        {
            using var resp = await _http.SendAsync(Req(HttpMethod.Post, ApiBase + "download", JsonSerializer.Serialize(new { file_id = fileId, sub_format = "srt" })), ct).ConfigureAwait(false);
            if ((int)resp.StatusCode == 406) throw new SubtitleServiceException(_token == null
                ? "The free daily download limit is used up. Sign in with a free OpenSubtitles account (optional, under the search box) for more downloads, or try again tomorrow."
                : "Your daily download limit on OpenSubtitles is used up.");
            if ((int)resp.StatusCode is 401 or 403 && _token == null) throw new SubtitleServiceException("Downloads need a free OpenSubtitles account. Sign in under the search box (optional account section) and try again.");
            resp.EnsureSuccessStatusCode();
            using var doc = JsonDocument.Parse(await resp.Content.ReadAsStringAsync(ct).ConfigureAwait(false));
            var link = doc.RootElement.TryGetProperty("link", out var l) ? l.GetString() : null;
            if (!Uri.TryCreate(link, UriKind.Absolute, out var uri)) throw new SubtitleServiceException("The service did not return a download address.");
            EnsureHost(uri);
            using var file = await _http.GetAsync(uri, ct).ConfigureAwait(false);
            file.EnsureSuccessStatusCode();
            var bytes = await file.Content.ReadAsByteArrayAsync(ct).ConfigureAwait(false);
            if (bytes.Length == 0 || bytes.Length > 5 * 1024 * 1024) throw new SubtitleServiceException("The downloaded subtitle was empty or too large.");
            return DecodeText(bytes);
        }
        catch (SubtitleServiceException) { throw; }
        catch (OperationCanceledException) { throw; }
        catch (Exception ex) { _log.Warn($"Subtitle download failed ({ex.GetType().Name})."); throw new SubtitleServiceException("The subtitle could not be downloaded."); }
    }

    private static string DecodeText(byte[] b)
    {
        if (b.Length >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) return Encoding.UTF8.GetString(b, 3, b.Length - 3);
        try { return new UTF8Encoding(false, throwOnInvalidBytes: true).GetString(b); }
        catch (DecoderFallbackException) { return Encoding.Latin1.GetString(b); }
    }
}
