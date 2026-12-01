using System.Numerics;
using System.Security.Cryptography;

namespace FeatherView.Core.Media;

public sealed record DuplicateGroup(IReadOnlyList<MediaFile> Files, bool Exact);

/// <summary>Finds duplicate files: identical content (size, then a quick fingerprint, then SHA-256) and, from picture fingerprints, near-identical pictures.</summary>
public static class DuplicateFinder
{
    public static List<DuplicateGroup> FindExact(IEnumerable<MediaFile> files, IProgress<double>? progress = null, CancellationToken ct = default)
    {
        var bySize = files.Where(f => f.Length > 0).GroupBy(f => f.Length).Where(g => g.Count() > 1).ToList();
        var result = new List<DuplicateGroup>();
        int done = 0, total = Math.Max(1, bySize.Sum(g => g.Count()));
        foreach (var sizeGroup in bySize)
        {
            ct.ThrowIfCancellationRequested();
            // cheap first pass: hash only the first 64 KB; only files that still match are hashed completely
            var quick = new Dictionary<string, List<MediaFile>>();
            foreach (var f in sizeGroup)
            {
                var h = TryHash(f.Path, partial: true);
                if (h != null) { if (!quick.TryGetValue(h, out var l)) quick[h] = l = new(); l.Add(f); }
                progress?.Report(++done / (double)total * 0.5);
            }
            foreach (var q in quick.Values.Where(l => l.Count > 1))
            {
                var full = new Dictionary<string, List<MediaFile>>();
                foreach (var f in q)
                {
                    ct.ThrowIfCancellationRequested();
                    var h = TryHash(f.Path, partial: false);
                    if (h != null) { if (!full.TryGetValue(h, out var l)) full[h] = l = new(); l.Add(f); }
                }
                result.AddRange(full.Values.Where(l => l.Count > 1).Select(l => new DuplicateGroup(l.OrderBy(x => x.Path, StringComparer.OrdinalIgnoreCase).ToList(), true)));
            }
        }
        progress?.Report(1);
        return result.OrderByDescending(g => g.Files.Count * g.Files[0].Length).ToList();
    }

    private static string? TryHash(string path, bool partial)
    {
        try
        {
            using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 65536, FileOptions.SequentialScan);
            using var sha = SHA256.Create();
            if (!partial) return Convert.ToHexString(sha.ComputeHash(fs));
            var buf = new byte[65536]; int n = fs.Read(buf, 0, buf.Length);
            return Convert.ToHexString(sha.ComputeHash(buf, 0, n));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return null; }
    }

    /// <summary>Difference hash: 9x8 grey pixels (row after row, 72 bytes) become 64 bits (is each pixel brighter than its right neighbour).</summary>
    public static ulong DifferenceHash(ReadOnlySpan<byte> grey9x8)
    {
        if (grey9x8.Length < 72) throw new ArgumentException("9x8 = 72 grey values are needed.");
        ulong h = 0; int bit = 0;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++, bit++)
                if (grey9x8[y * 9 + x] > grey9x8[y * 9 + x + 1]) h |= 1UL << bit;
        return h;
    }

    public static int Distance(ulong a, ulong b) => BitOperations.PopCount(a ^ b);

    /// <summary>Groups pictures whose fingerprints differ by at most <paramref name="maxDistance"/> bits (0-64; 5 finds the same picture saved or resized differently).</summary>
    public static List<DuplicateGroup> ClusterSimilar(IReadOnlyList<(MediaFile File, ulong Hash)> items, int maxDistance)
    {
        var parent = Enumerable.Range(0, items.Count).ToArray();
        int Find(int x) { while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; } return x; }
        for (int i = 0; i < items.Count; i++)
            for (int j = i + 1; j < items.Count; j++)
                if (Distance(items[i].Hash, items[j].Hash) <= maxDistance) parent[Find(j)] = Find(i);
        return Enumerable.Range(0, items.Count).GroupBy(Find).Where(g => g.Count() > 1)
            .Select(g => new DuplicateGroup(g.Select(i => items[i].File).OrderByDescending(f => f.Length).ToList(), false)).ToList();
    }
}
