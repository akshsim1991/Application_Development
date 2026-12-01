using System.Text;
using System.Text.RegularExpressions;

namespace FeatherView.Core.Media;

public sealed record RenameItem(string From, string To, string? Problem);

/// <summary>
/// Batch rename with a pattern: {name} original name, {n} counter ({n:3} = 001), {date} / {date:yyyyMMdd_HHmm} modified date,
/// {parent} folder name, {ext} extension. Optional find/replace and upper/lower case. Never overwrites: clashes are reported before anything happens.
/// </summary>
public static class BatchRename
{
    public static List<RenameItem> Plan(IReadOnlyList<string> files, string pattern, int start = 1, string? find = null, string? replace = null, bool ignoreCase = true, string caseMode = "none")
    {
        var plan = new List<RenameItem>();
        var targets = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < files.Count; i++)
        {
            var from = files[i];
            var dir = Path.GetDirectoryName(from) ?? "";
            var name = Path.GetFileNameWithoutExtension(from); var ext = Path.GetExtension(from);
            var mod = File.Exists(from) ? File.GetLastWriteTime(from) : DateTime.Now;
            var s = Regex.Replace(pattern, @"\{(name|n|date|parent|ext)(?::([^}]*))?\}", m => m.Groups[1].Value switch
            {
                "name" => name,
                "n" => (start + i).ToString(new string('0', int.TryParse(m.Groups[2].Value, out var w) ? Math.Clamp(w, 1, 8) : 1)),
                "date" => mod.ToString(m.Groups[2].Success && m.Groups[2].Value.Length > 0 ? m.Groups[2].Value : "yyyy-MM-dd"),
                "parent" => Path.GetFileName(dir),
                "ext" => ext.TrimStart('.'),
                _ => m.Value,
            });
            if (!string.IsNullOrEmpty(find)) s = s.Replace(find, replace ?? "", ignoreCase ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal);
            s = caseMode switch { "upper" => s.ToUpperInvariant(), "lower" => s.ToLowerInvariant(), _ => s };
            foreach (var c in Path.GetInvalidFileNameChars()) s = s.Replace(c, '_');
            s = s.Trim().TrimEnd('.');
            if (!pattern.Contains("{ext", StringComparison.Ordinal) && !Path.HasExtension(s)) s += ext;       // the extension stays unless the pattern sets it
            string? problem = null;
            if (s.Length == 0 || s == ext) problem = "The new name is empty.";
            var to = Path.Combine(dir, s);
            if (problem == null && !to.Equals(from, StringComparison.OrdinalIgnoreCase) && File.Exists(to) && !files.Contains(to, StringComparer.OrdinalIgnoreCase)) problem = "A file with this name already exists.";
            if (problem == null) { targets[to] = targets.GetValueOrDefault(to) + 1; }
            plan.Add(new RenameItem(from, to, problem));
        }
        // the same new name twice inside the batch
        return plan.Select(p => p.Problem == null && targets.GetValueOrDefault(p.To) > 1 ? p with { Problem = "Two files would get this name." } : p).ToList();
    }

    /// <summary>Renames in two steps (to temporary names first) so swaps and shifted numbers cannot collide. Returns the files that were renamed.</summary>
    public static List<RenameItem> Apply(IReadOnlyList<RenameItem> plan)
    {
        var todo = plan.Where(p => p.Problem == null && !p.From.Equals(p.To, StringComparison.Ordinal)).ToList();
        var temps = new List<(RenameItem Item, string Temp)>();
        var done = new List<RenameItem>();
        try
        {
            foreach (var p in todo)
            {
                var tmp = Path.Combine(Path.GetDirectoryName(p.From)!, ".fvrename-" + Guid.NewGuid().ToString("N"));
                File.Move(p.From, tmp); temps.Add((p, tmp));
            }
            foreach (var (item, tmp) in temps) { File.Move(tmp, item.To); done.Add(item); }
        }
        catch
        {
            foreach (var (item, tmp) in temps.Where(t => File.Exists(t.Temp))) { try { File.Move(tmp, item.From); } catch { } }     // undo what can be undone
            throw;
        }
        return done;
    }
}
