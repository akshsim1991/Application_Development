using System.Text.Json;
using System.Text.Json.Serialization;
using FeatherView.Core.Infrastructure;

namespace FeatherView.Core.Video;

public sealed class Bookmark
{
    [JsonPropertyName("time")] public double Time { get; set; }
    [JsonPropertyName("name")] public string Name { get; set; } = "";
}

public sealed class BookmarkFile { public Dictionary<string, List<Bookmark>> Videos { get; set; } = new(); }

[JsonSourceGenerationOptions(WriteIndented = true, PropertyNameCaseInsensitive = true)]
[JsonSerializable(typeof(BookmarkFile))]
internal sealed partial class BookmarkJsonContext : JsonSerializerContext { }

/// <summary>Named positions in videos (like MPC-HC and KMPlayer bookmarks), stored per video in a small local JSON file.</summary>
public sealed class BookmarkStore
{
    private readonly string _path;
    private readonly ILog _log;
    private BookmarkFile _data = new();

    public BookmarkStore(string path, ILog? log = null)
    {
        _path = path; _log = log ?? NullLog.Instance;
        try { if (File.Exists(path)) _data = JsonSerializer.Deserialize(File.ReadAllText(path), BookmarkJsonContext.Default.BookmarkFile) ?? new(); }
        catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException) { _log.Warn($"Bookmarks could not be read ({ex.GetType().Name})."); }
    }

    public IReadOnlyList<Bookmark> For(string key) => _data.Videos.TryGetValue(key, out var l) ? l.OrderBy(b => b.Time).ToList() : new List<Bookmark>();

    public void Add(string key, double time, string? name = null)
    {
        if (!_data.Videos.TryGetValue(key, out var l)) _data.Videos[key] = l = new List<Bookmark>();
        if (l.Any(b => Math.Abs(b.Time - time) < 1)) return;               // one per second is enough
        l.Add(new Bookmark { Time = Math.Round(time, 1), Name = string.IsNullOrWhiteSpace(name) ? TimeCode.Format(time) : name.Trim() });
        if (l.Count > 200) l.RemoveAt(0);
        Save();
    }

    public void Remove(string key, Bookmark b) { if (_data.Videos.TryGetValue(key, out var l) && l.Remove(b)) { if (l.Count == 0) _data.Videos.Remove(key); Save(); } }
    public void Clear(string key) { if (_data.Videos.Remove(key)) Save(); }

    private void Save()
    {
        try
        {
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(_path)!);
            File.WriteAllText(_path, JsonSerializer.Serialize(_data, BookmarkJsonContext.Default.BookmarkFile));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { _log.Warn($"Bookmarks could not be saved ({ex.GetType().Name})."); }
    }
}
