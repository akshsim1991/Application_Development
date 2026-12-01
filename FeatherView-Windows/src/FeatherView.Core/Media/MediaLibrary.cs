using System.Text.Json;
using System.Text.Json.Serialization;
using FeatherView.Core.Infrastructure;

namespace FeatherView.Core.Media;

public enum ColorLabel { None, Red, Yellow, Green, Blue, Purple }

public sealed class MediaTag
{
    [JsonPropertyName("rating")] public int Rating { get; set; }
    [JsonPropertyName("label")] public ColorLabel Label { get; set; }
    [JsonPropertyName("keywords")] public List<string> Keywords { get; set; } = new();
    public bool IsEmpty => Rating == 0 && Label == ColorLabel.None && Keywords.Count == 0;
}

public sealed class LibraryFile { public Dictionary<string, MediaTag> Items { get; set; } = new(); }

[JsonSourceGenerationOptions(WriteIndented = true, PropertyNameCaseInsensitive = true, UseStringEnumConverter = true)]
[JsonSerializable(typeof(LibraryFile))]
internal sealed partial class LibraryJsonContext : JsonSerializerContext { }

/// <summary>Star ratings, colour labels and keywords for pictures and videos, kept in a small local JSON file (the files themselves are never touched).</summary>
public sealed class MediaLibrary
{
    private readonly string _path;
    private readonly ILog _log;
    private readonly object _gate = new();
    private LibraryFile _data = new();

    public MediaLibrary(string path, ILog? log = null)
    {
        _path = path; _log = log ?? NullLog.Instance;
        try { if (File.Exists(path)) _data = JsonSerializer.Deserialize(File.ReadAllText(path), LibraryJsonContext.Default.LibraryFile) ?? new(); }
        catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException) { _log.Warn($"The library could not be read ({ex.GetType().Name})."); }
    }

    private static string Key(string path) => path.ToLowerInvariant();

    public MediaTag Get(string path) { lock (_gate) return _data.Items.TryGetValue(Key(path), out var t) ? t : new MediaTag(); }

    private void Change(string path, Action<MediaTag> edit)
    {
        lock (_gate)
        {
            var k = Key(path);
            var t = _data.Items.TryGetValue(k, out var e) ? e : new MediaTag();
            edit(t);
            if (t.IsEmpty) _data.Items.Remove(k); else _data.Items[k] = t;
        }
    }

    public void SetRating(string path, int stars) => Change(path, t => t.Rating = Math.Clamp(stars, 0, 5));
    public void SetLabel(string path, ColorLabel label) => Change(path, t => t.Label = label);
    public void SetKeywords(string path, IEnumerable<string> words) =>
        Change(path, t => t.Keywords = words.Select(w => w.Trim()).Where(w => w.Length > 0).Distinct(StringComparer.OrdinalIgnoreCase).Take(50).ToList());

    /// <summary>"holiday, family" becomes two keywords.</summary>
    public static List<string> ParseKeywords(string? text) =>
        (text ?? "").Split(new[] { ',', ';', '\n' }, StringSplitOptions.RemoveEmptyEntries).Select(w => w.Trim()).Where(w => w.Length > 0).Distinct(StringComparer.OrdinalIgnoreCase).ToList();

    /// <summary>A file was renamed or moved by Feather View: its rating, label and keywords follow it.</summary>
    public void Move(string from, string to)
    {
        lock (_gate)
            if (_data.Items.Remove(Key(from), out var t)) _data.Items[Key(to)] = t;
    }

    public bool MatchesKeyword(string path, string text)
    {
        var t = Get(path);
        return t.Keywords.Any(k => k.Contains(text, StringComparison.OrdinalIgnoreCase));
    }

    public void Save()
    {
        try
        {
            string json; lock (_gate) json = JsonSerializer.Serialize(_data, LibraryJsonContext.Default.LibraryFile);
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(_path)!);
            var tmp = _path + ".tmp"; File.WriteAllText(tmp, json); File.Move(tmp, _path, true);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { _log.Warn($"The library could not be saved ({ex.GetType().Name})."); }
    }
}
