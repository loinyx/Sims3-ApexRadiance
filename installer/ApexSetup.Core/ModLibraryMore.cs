using System.Security.Cryptography;

namespace ApexSetup;

public static partial class ModLibrary
{
    // a folder moved into another (never into itself or below itself), its switched-off copy, notes and merges along
    public static string MoveFolder(string docs, string rel, string intoRel, IReadOnlyCollection<string>? locked = null)
    {
        ModProfiles.CheckCanSwitch();
        var to = Path.Combine(intoRel, Path.GetFileName(rel));
        if (to.Equals(rel, StringComparison.OrdinalIgnoreCase)) return rel;
        if (intoRel.Equals(rel, StringComparison.OrdinalIgnoreCase) || intoRel.StartsWith(rel + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new SetupException("A folder can't be moved into itself.");
        MoveWithOffCopy(docs, rel, to, locked: locked);
        return to;
    }

    public const int MaxGamePath = 259;

    // a folder name from a display name: its letters, digits and spaces, at most 60 characters; null when nothing is left
    static string? SafeFolder(string name)
    {
        var s = new string(name.Select(c => char.IsLetterOrDigit(c) || c is ' ' or '-' or '_' ? c : ' ').ToArray()).Trim();
        while (s.Contains("  ")) s = s.Replace("  ", " ");
        return s.Length == 0 ? null : s.Length > 60 ? s[..60].Trim() : s;
    }

    internal static bool SafeFileName(string n) => n.Length is > 0 and < 200 && n.IndexOfAny(Path.GetInvalidFileNameChars()) < 0 && n is not ("." or "..")
        && !ReservedName(n);

    // packages that are on and the same file twice (equal size, then equal SHA-256), each pointing at the other copy's path;
    // shortcut: files over 512 MB are not hashed (rare, slow to read), upgrade if players report duplicates that big
    public static Dictionary<string, string> Duplicates(IReadOnlyList<ModFile> mods)
    {
        var found = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var group in mods.Where(m => m.Enabled && m.FileType == "package" && m.Size is > 0 and < 512L << 20).GroupBy(m => m.Size).Where(g => g.Count() > 1))
        {
            var byHash = new Dictionary<string, string>();
            foreach (var m in group.OrderBy(m => m.Rel, StringComparer.OrdinalIgnoreCase))
            {
                string hash;
                try { hash = HashOf(m.Path); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { continue; }
                if (byHash.TryGetValue(hash, out var first)) { found[m.Path] = first; found.TryAdd(first, m.Path); }
                else byHash[hash] = m.Path;
            }
        }
        return found;
    }

    // (a reload of the Mods screen hashes the same files again: kept per path while its size and time stay)
    static string HashOf(string path)
    {
        var f = new FileInfo(path);
        var stamp = (f.Length, f.LastWriteTimeUtc);
        if (_hashes.TryGetValue(path, out var hit) && hit.Stamp == stamp) return hit.Hash;
        using var s = File.OpenRead(path);
        var hash = Convert.ToHexString(SHA256.HashData(s));
        _hashes[path] = (stamp, hash);
        return hash;
    }
    static readonly System.Collections.Concurrent.ConcurrentDictionary<string, ((long, DateTime) Stamp, string Hash)> _hashes = new(StringComparer.OrdinalIgnoreCase);
}

// How the Mods screen was left (the place, list or grid, the sort, the side groups folded) and when the game last closed,
// in %LOCALAPPDATA%\Apex Launcher\mods-view.txt as key=value lines.
public static class ModViewPrefs
{
    public sealed record Prefs(string? Place, bool Grid, int Sort, List<string> Collapsed);

    static string FilePath => Path.Combine(Paths.Data, "mods-view.txt");

    static Dictionary<string, string> Read()
    {
        var d = new Dictionary<string, string>();
        try
        {
            if (File.Exists(FilePath))
                foreach (var l in File.ReadAllLines(FilePath))
                    if (l.IndexOf('=') is > 0 and var k) d[l[..k]] = l[(k + 1)..];
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        return d;
    }

    static void Write(Dictionary<string, string> d)
    {
        try { Directory.CreateDirectory(Paths.Data); File.WriteAllLines(FilePath, d.Select(x => $"{x.Key}={x.Value.Replace('\n', ' ')}")); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }

    public static Prefs Load()
    {
        var d = Read();
        return new Prefs(d.GetValueOrDefault("place"), d.GetValueOrDefault("grid") == "1", int.TryParse(d.GetValueOrDefault("sort"), out var s) ? Math.Clamp(s, 0, 5) : 0,
            (d.GetValueOrDefault("collapsed") ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries).ToList());
    }

    public static void Save(Prefs p)
    {
        var d = Read();
        if (p.Place is not null) d["place"] = p.Place;
        d["grid"] = p.Grid ? "1" : "0";
        d["sort"] = p.Sort.ToString();
        d["collapsed"] = string.Join(",", p.Collapsed);
        Write(d);
    }

    // newer versions of merged mods the player put off ("Later"), by file: one that changes again is offered again
    public static string LaterKey(ModFile m) { var f = new FileInfo(m.Path); return $"{m.Rel}*{(f.Exists ? f.Length : 0)}*{(f.Exists ? f.LastWriteTimeUtc.Ticks : 0)}"; }
    public static List<string> MergeLater
    {
        get => (Read().GetValueOrDefault("mergelater") ?? "").Split('|', StringSplitOptions.RemoveEmptyEntries).ToList();
        set { var d = Read(); d["mergelater"] = string.Join("|", value.Distinct(StringComparer.OrdinalIgnoreCase).TakeLast(500)); Write(d); }
    }

    // the end of the last game session: mods newer than it are "new since last play"
    public static DateTime? LastPlay
    {
        get => DateTime.TryParse(Read().GetValueOrDefault("lastplay"), null, System.Globalization.DateTimeStyles.RoundtripKind, out var t) ? t : null;
        set { var d = Read(); if (value is { } v) d["lastplay"] = v.ToString("o"); else d.Remove("lastplay"); Write(d); }
    }
}
