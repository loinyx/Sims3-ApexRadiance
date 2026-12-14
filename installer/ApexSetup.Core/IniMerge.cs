using System.Text;

namespace ApexSetup;

// Sims 3 Modernization's ts3native.ini on an update. The player's file stays the base, with its comments and order; the
// release's new sections and keys are added (with the comments above them, after the key before them in the release);
// a value still equal to the previous release's shipped one takes the new default; a key the release dropped goes only
// when its value is still the shipped one. The release's ini is kept as <ini>.shipped to tell those apart; with no such
// copy yet (the first update) only missing keys are added. Bytes pass through as Latin-1, so any encoding but UTF-16
// survives; a UTF-16 file is left as it is.
public static class IniMerge
{
    // the player's ini at path updated from the release's at shipped; the file as it was is kept as <path>.bak
    public static void Update(string path, string shipped)
    {
        var mine = File.ReadAllBytes(path);
        if (mine is [0xFF, 0xFE, ..] or [0xFE, 0xFF, ..]) return;
        var oldPath = path + ".shipped";
        var was = Encoding.Latin1.GetString(mine);
        var merged = Merge(was, File.ReadAllText(shipped, Encoding.Latin1), File.Exists(oldPath) ? File.ReadAllText(oldPath, Encoding.Latin1) : null);
        if (merged == was) return;
        Fs.Copy(path, path + ".bak");
        Fs.Write(path, merged, Encoding.Latin1);
    }

    sealed record Line(string Section, string? Key, string? Value, bool Header, bool Comment);

    // as GetPrivateProfileString reads it: [section], key=value (both trimmed, names without case), ';' or '#' lines are comments
    static Line[] Parse(List<string> lines)
    {
        var r = new Line[lines.Count];
        var section = "";
        for (var i = 0; i < lines.Count; i++)
        {
            var t = lines[i].Trim();
            if (t.StartsWith('[') && t.IndexOf(']') is var e and > 0) { section = t[1..e].Trim(); r[i] = new(section, null, null, true, false); }
            else if (t.StartsWith(';') || t.StartsWith('#')) r[i] = new(section, null, null, false, true);
            else if (t.IndexOf('=') is var q and > 0) r[i] = new(section, t[..q].Trim(), t[(q + 1)..].Trim(), false, false);
            else r[i] = new(section, null, null, false, false);
        }
        return r;
    }

    static string Id(string section, string key) => section + "\n" + key;

    // first occurrence of each key (the one the game reads) -> its value
    static Dictionary<string, string> Values(Line[] p)
    {
        var d = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var l in p) if (l.Key is not null) d.TryAdd(Id(l.Section, l.Key), l.Value!);
        return d;
    }

    // the comment lines right above line i
    static List<string> CommentsAbove(List<string> lines, Line[] p, int i)
    {
        var s = i;
        while (s > 0 && p[s - 1].Comment) s--;
        return lines.GetRange(s, i - s);
    }

    static List<string> Split(string text) => [.. text.Split('\n').Select(l => l.TrimEnd('\r'))];

    public static string Merge(string player, string shipped, string? oldShipped)
    {
        var eol = player.Contains("\r\n") || !player.Contains('\n') && shipped.Contains("\r\n") ? "\r\n" : "\n";
        var lines = Split(player);
        var nw = Split(shipped);
        var np = Parse(nw);
        var newValues = Values(np);
        List<string>? ol = oldShipped is null ? null : Split(oldShipped);
        var op = ol is null ? null : Parse(ol);
        var oldValues = op is null ? null : Values(op);

        // values the player never changed: the new default, or gone with the release's key
        // (only a key's first occurrence, the one the game reads)
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var pp = Parse(lines);
        var drop = new List<int>();
        for (var i = 0; i < pp.Length; i++)
        {
            if (pp[i].Key is not { } key || !seen.Add(Id(pp[i].Section, key))) continue;
            var id = Id(pp[i].Section, key);
            if (oldValues is null || !oldValues.TryGetValue(id, out var old) || pp[i].Value != old) continue;
            if (newValues.TryGetValue(id, out var now))
            {
                if (now == old) continue;
                var eq = lines[i].IndexOf('=');
                var after = lines[i][(eq + 1)..];
                lines[i] = lines[i][..(eq + 1)] + after[..(after.Length - after.TrimStart().Length)] + now;
            }
            else
            {
                drop.Add(i);
                // its comment goes with it while it is still the shipped one
                var mine = CommentsAbove(lines, pp, i);
                var oi = Array.FindIndex(op!, l => l.Key is not null && string.Equals(Id(l.Section, l.Key), id, StringComparison.OrdinalIgnoreCase));
                if (mine.Count > 0 && mine.SequenceEqual(CommentsAbove(ol!, op!, oi))) drop.AddRange(Enumerable.Range(i - mine.Count, mine.Count));
            }
        }
        foreach (var i in drop.Distinct().OrderDescending()) lines.RemoveAt(i);

        // the release's sections and keys the player's file lacks
        int Find(Func<Line, bool> match) { var p = Parse(lines); return Array.FindIndex(p, l => match(l)); }
        bool Same(string a, string b) => string.Equals(a, b, StringComparison.OrdinalIgnoreCase);
        var sections = np.Where(l => l.Header).Select(l => l.Section).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        for (var s = 0; s < sections.Count; s++)
        {
            var name = sections[s];
            var at = Find(l => l.Header && Same(l.Section, name));
            if (at < 0)
            {
                // the whole section (with the comments above its header), before the next of the release's sections the file has
                var h = Array.FindIndex(np, l => l.Header && Same(l.Section, name));
                var start = h;
                while (start > 0 && np[start - 1].Comment) start--;
                var end = h + 1;
                while (end < np.Length && !np[end].Header) end++;
                while (end > start && np[end - 1].Comment) end--; // (the next header's comments)
                while (end > start && nw[end - 1].Trim().Length == 0) end--;
                var block = nw.GetRange(start, end - start);
                var next = sections.Skip(s + 1).Select(n => Find(l => l.Header && Same(l.Section, n))).FirstOrDefault(i => i >= 0, -1);
                if (next >= 0)
                {
                    var p = Parse(lines);
                    while (next > 0 && p[next - 1].Comment) next--;
                    lines.InsertRange(next, [.. block, ""]);
                }
                else
                {
                    var tail = lines.Count;
                    while (tail > 0 && lines[tail - 1].Trim().Length == 0) tail--;
                    lines.InsertRange(tail, tail > 0 ? ["", .. block] : block);
                }
                continue;
            }
            var anchor = at;
            for (var i = 0; i < np.Length; i++)
            {
                if (np[i].Key is not { } key || !Same(np[i].Section, name)) continue;
                var mine = Find(l => l.Key is not null && Same(l.Section, name) && Same(l.Key, key));
                if (mine >= 0) { if (mine > anchor) anchor = mine; continue; }
                var block = CommentsAbove(nw, np, i);
                block.Add(nw[i]);
                lines.InsertRange(anchor + 1, block);
                anchor += block.Count;
            }
        }
        return string.Join(eol, lines);
    }
}
