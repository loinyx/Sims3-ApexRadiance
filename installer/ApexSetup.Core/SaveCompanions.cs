using System.Text.Json;
using System.Text.RegularExpressions;

namespace ApexSetup;

// Data a mod keeps for each save outside Saves (the game writes a save's folder anew on every save, so nothing of a mod's
// can live in it). A mod declares it in <Documents>\Save companions (Apex Launcher)\<mod>.json:
//   { "paths": ["MyMod/{key}", "MyMod/{key}.dat"], "key": { "allowed": "A-Za-z0-9._-", "replace": "_", "maxLength": 100 } }
// paths: folders or files relative to the game's Documents folder, each with {key}, never in Saves or Mods. key: how the
// save's folder name (<name>.sims3) becomes {key}: each character outside allowed (a regex character class) and a leading
// '.' become replace, then it is cut to maxLength; without it {key} is the folder name. Backups hold the data under
// apex-companions/<mod>/<path> beside the save's folder; restore, rename, duplicate, delete, export and import carry it.
public sealed record SaveCompanion(string Mod, List<string> Paths, Func<string, string> Key);

public static class SaveCompanions
{
    public const string Top = "apex-companions/";
    public static string DeclDir(string docs) => Path.Combine(docs, "Save companions (Apex Launcher)");
    static string WorkRoot(string docs) => Path.Combine(DeclDir(docs), ".apex-work");
    static readonly Regex Plain = new("^[A-Za-z0-9._-]{1,64}$");
    // key.allowed: letters, digits, ranges of them and plain punctuation, nothing a regular expression reads otherwise
    static readonly Regex Allowed = new(@"^(?:[A-Za-z0-9]-[A-Za-z0-9]|[A-Za-z0-9 ._~!#$%&'()+,;=@{}-])+$");
    static readonly EnumerationOptions Deep = new() { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint };

    // the declarations that can be used; one that can't be read or points where it must not is logged and left out
    public static List<SaveCompanion> Of(string docs)
    {
        var list = new List<SaveCompanion>();
        try
        {
            if (!Directory.Exists(DeclDir(docs))) return list;
            foreach (var f in Directory.EnumerateFiles(DeclDir(docs), "*.json").Order(StringComparer.OrdinalIgnoreCase))
                // (whatever a mod's file holds, it can't stop a backup or the start-up recovery)
                try { list.Add(Read(docs, f)); }
                catch (Exception e) { Engine.Log(new InvalidDataException($"save companion {Path.GetFileName(f)} left out: {e.Message}", e)); }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        return list;
    }

    static SaveCompanion Read(string docs, string file)
    {
        var mod = Path.GetFileNameWithoutExtension(file);
        if (!Plain.IsMatch(mod) || mod.EndsWith('.')) throw new InvalidDataException("the file name is not a plain name");
        using var j = JsonDocument.Parse(File.ReadAllText(file));
        var paths = j.RootElement.GetProperty("paths").EnumerateArray().Select(p => (p.GetString() ?? throw new InvalidDataException("a path that is not text")).Replace('\\', '/').Trim('/')).ToList();
        if (paths.Count == 0) throw new InvalidDataException("no paths");
        var root = Path.GetFullPath(docs) + Path.DirectorySeparatorChar;
        foreach (var p in paths)
            if (!p.Contains("{key}") || Path.IsPathRooted(p) || p.Contains(':') || p.Split('/').Any(s => s is "" or "." or "..") || Theirs(p.Split('/')[0])
                || !Path.GetFullPath(Path.Combine(docs, p.Replace("{key}", "k"))).StartsWith(root, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"{p}: a path in the Documents folder with {{key}}, outside Saves and Mods");
        // (a place inside another would be in a backup twice, and a restore of it would fail)
        if (paths.Any(a => paths.Any(b => !ReferenceEquals(a, b) && (a + "/").StartsWith(b + "/", StringComparison.OrdinalIgnoreCase))))
            throw new InvalidDataException("one path is inside another, or given twice");
        Func<string, string> key = n => n;
        if (j.RootElement.TryGetProperty("key", out var k))
        {
            var allowed = k.GetProperty("allowed").GetString() ?? "";
            if (!Allowed.IsMatch(allowed)) throw new InvalidDataException("key.allowed: only letters, digits, ranges of them and plain punctuation");
            var other = new Regex($"[^{allowed}]");
            var replace = k.TryGetProperty("replace", out var r) ? r.GetString() ?? "_" : "_";
            var max = k.TryGetProperty("maxLength", out var m) ? m.GetInt32() : 255;
            if (max < 1) throw new InvalidDataException("key.maxLength: 1 or more");
            key = n =>
            {
                var s = other.Replace(n, _ => replace);
                if (s.StartsWith('.')) s = replace + s[1..];
                return s.Length > max ? s[..max] : s;
            };
        }
        return new(mod, paths, key);
    }

    // the game's saves and mods, and the launcher's and Apex Radiance's own folders (Windows drops a name's trailing dots and spaces)
    static bool Theirs(string top) => top.TrimEnd('.', ' ') is var t && (t.Equals("Saves", StringComparison.OrdinalIgnoreCase) || t.Equals("Mods", StringComparison.OrdinalIgnoreCase)
        || t.Equals("Apex Radiance", StringComparison.OrdinalIgnoreCase) || t.EndsWith(" (Apex Launcher)", StringComparison.OrdinalIgnoreCase));
    static readonly Regex Device = new(@"^(CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³])(\..*)?$", RegexOptions.IgnoreCase);

    // the save's {key} for this mod, or null when the rule makes no usable file name of it, or one that would name Saves,
    // Mods or another folder that is not the mod's (a save called "Saves" with a rule that drops ".sims3")
    static string? KeyOf(SaveCompanion c, string save) =>
        c.Key(save + ".sims3") is { Length: > 0 } k && !k.EndsWith('.') && !k.EndsWith(' ') && k.IndexOfAny(Path.GetInvalidFileNameChars()) < 0 && !Device.IsMatch(k)
        && !c.Paths.Any(p => Theirs(p.Replace("{key}", k).Split('/')[0])) ? k : null;
    static string Full(string docs, string path, string key) => Path.Combine(docs, path.Replace("{key}", key));
    static bool Exists(string p) => File.Exists(p) || Directory.Exists(p);

    // another save, in the game, kept out of it or lost (only its .backup is left, which Rescue brings back), whose data
    // is in the same place (two names one key rule makes alike; keys compare as Windows compares file names)
    static bool Shared(string docs, SaveCompanion c, string key, string? but) =>
        new[] { Path.Combine(docs, "Saves"), SaveCopies.StoredDir(docs) }.SelectMany(Saves.In).Concat(SaveCopies.Lost(docs))
            .Any(s => !s.Name.Equals(but, StringComparison.OrdinalIgnoreCase) && string.Equals(KeyOf(c, s.Name), key, StringComparison.OrdinalIgnoreCase));

    // each mod's place for this save and the one for another name (null when the rule gives none for either)
    static IEnumerable<(SaveCompanion C, string Path, string From, string? To)> Places(string docs, string save, string? other = null)
    {
        foreach (var c in Of(docs))
            if (KeyOf(c, save) is { } key)
                foreach (var p in c.Paths)
                    yield return (c, p, Full(docs, p, key), other is null ? null : KeyOf(c, other) is { } to && !to.Equals(key, StringComparison.OrdinalIgnoreCase) ? Full(docs, p, to) : null);
    }

    // the files that go into a backup of the save: (name in the zip, file); a place that is not there has none
    internal static List<(string Entry, string File)> Files(string docs, string save)
    {
        var list = new List<(string, string)>();
        foreach (var (c, p, full, _) in Places(docs, save))
        {
            var entry = Top + c.Mod + "/" + p;
            if (File.Exists(full)) list.Add((entry, full));
            else if (Directory.Exists(full))
                foreach (var f in Directory.EnumerateFiles(full, "*", Deep).Where(f => !Saves.Passing(f)))
                    list.Add((entry + "/" + Path.GetRelativePath(full, f).Replace('\\', '/'), f));
        }
        return list;
    }

    // ---------- from a backup ----------

    // A zip's companion data laid out and checked in a work folder (the same checks and bounds as the save's files), before
    // anything changes. Null: it has none.
    internal static string? Unpack(string docs, string zip, CancellationToken ct)
    {
        using (var z = System.IO.Compression.ZipFile.OpenRead(zip))
            if (!z.Entries.Any(e => IsCompanion(e.FullName))) return null;
        var work = Path.Combine(WorkRoot(docs), Guid.NewGuid().ToString("N"));
        try { SaveCopies.Unzip(zip, work, ct, Top); }
        catch { Drop(work); throw; }
        return work;
    }
    // the mod an entry of a backup belongs to (apex-companions/<mod>/...)
    internal static string ModOf(string entry) => entry[Top.Length..] is var rest && rest.IndexOf('/') is var at and > 0 ? rest[..at] : rest;

    // a mod's data that can't be read for a backup: that mod is left out of it (SaveCopies.Zip)
    public sealed class UnreadableException(string mod, string why) : IOException($"save companion {mod}: left out of the backup, {why}")
    {
        public string Mod { get; } = mod;
    }

    internal static bool IsCompanion(string entry) => entry.Replace('\\', '/').StartsWith(Top, StringComparison.Ordinal);

    // What Unpack laid out, put in the save's places. What is there leaves for the Recycle Bin (on a restore over the save
    // its "before restoring" backup holds it; otherwise no save uses it: a gone save's leftover), unless another save uses
    // the place. replace: a place the backup has nothing for when it has the mod's data goes too (it was not there that
    // day). A backup without the mod's data
    // (made before the mod declared it) leaves the mod's places as they are. Only the places declared now are written; the
    // work folder is removed.
    internal static void PutIn(string docs, string work, string save, bool replace)
    {
        try
        {
            foreach (var (c, p, to, _) in Places(docs, save))
            {
                var from = Path.Combine(work, c.Mod, p);
                // (data another save's name maps to as well stays as it is)
                var shared = Shared(docs, c, KeyOf(c, save)!, save);
                if (!Exists(from))
                {
                    if (replace && !shared && Directory.Exists(Path.Combine(work, c.Mod)) && Exists(to)) SaveCopies.Recycle(to);
                    continue;
                }
                if (Exists(to) && shared) { Engine.Log(new IOException($"save companion {c.Mod}: {to} is taken, left as it is")); continue; }
                Place(from, to);
            }
        }
        finally { Drop(work); }
    }

    internal static void FromZip(string docs, string zip, string save, bool replace, CancellationToken ct)
    {
        if (Unpack(docs, zip, ct) is { } work) PutIn(docs, work, save, replace);
    }

    // ---------- with the save ----------

    // a duplicate gets its own copy, made whole beside the place before it goes in (a copy cut short is removed); a place
    // another save uses keeps what it has, one no save uses (a gone save's leftover) goes to the Recycle Bin
    internal static void Copy(string docs, string from, string to, CancellationToken ct)
    {
        foreach (var (c, _, src, dst) in Places(docs, from, to))
            if (dst is not null && Exists(src))
            {
                if (Exists(dst) && Shared(docs, c, KeyOf(c, to)!, to)) { Engine.Log(new IOException($"save companion {c.Mod}: {dst} is taken, not copied")); continue; }
                Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
                var tmp = $"{dst}{NewMark}{Guid.NewGuid():N}";
                try
                {
                    if (File.Exists(src)) { File.Copy(src, tmp); if (SaveCopies.Sha(src) != SaveCopies.Sha(tmp)) throw new IOException("a copied file did not read back as written"); }
                    else SaveCopies.CopyDir(src, tmp, ct);
                    Place(tmp, dst);
                }
                catch { Drop(tmp); throw; }
            }
    }

    // a renamed save takes its data along, unless another save still uses the old place
    internal static void Move(string docs, string from, string to)
    {
        foreach (var (c, _, src, dst) in Places(docs, from, to))
            if (dst is not null && Exists(src) && !Shared(docs, c, KeyOf(c, from)!, to))
            {
                if (Exists(dst)) { Engine.Log(new IOException($"save companion {c.Mod}: {dst} is taken, not moved")); continue; }
                Place(src, dst);
            }
    }

    // a deleted save's data to the Recycle Bin, unless another save still uses it
    internal static void Delete(string docs, string save)
    {
        foreach (var (c, _, at, _) in Places(docs, save))
            if (Exists(at) && !Shared(docs, c, KeyOf(c, save)!, null)) SaveCopies.Recycle(at);
    }

    // from to to; what was at to steps aside first, comes back on a failure and goes to the Recycle Bin after (a crash
    // between the two moves leaves it as <place>.apex-old-<id>, which Tidy settles)
    static void Place(string from, string to)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(to)!);
        string? old = null;
        if (Exists(to)) { old = $"{to}{OldMark}{Guid.NewGuid():N}"; MoveAny(to, old); }
        try { MoveAny(from, to); }
        catch { if (old is not null) MoveAny(old, to); throw; }
        if (old is not null) try { SaveCopies.Recycle(old); } catch (Exception e) when (e is SetupException or IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }

    // (a folder can't move to another drive in one step: there it is copied beside the place, checked, renamed in, and the
    // original removed; the place never holds part of a copy, so a crash can't pass a part off as the whole)
    static void MoveAny(string from, string to)
    {
        if (File.Exists(from)) { Fs.Retry(() => File.Move(from, to)); return; }
        if (SaveCopies.Drive(from).Equals(SaveCopies.Drive(Path.GetDirectoryName(to)!), StringComparison.OrdinalIgnoreCase)) { Fs.Retry(() => Directory.Move(from, to)); return; }
        // (a copy cut short is removed, the original is whole; once the copy is whole, an original that won't go is only logged)
        var tmp = $"{to}{NewMark}{Guid.NewGuid():N}";
        try { SaveCopies.CopyDir(from, tmp, default); Fs.Retry(() => Directory.Move(tmp, to)); }
        catch { Drop(tmp); throw; }
        try { Directory.Delete(from, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }

    static void Drop(string dir)
    {
        try
        {
            if (File.Exists(dir)) File.Delete(dir);
            if (Directory.Exists(dir)) Directory.Delete(dir, true);
            if (Path.GetDirectoryName(dir) is { } up && Path.GetFileName(up) == ".apex-work" && !Directory.EnumerateFileSystemEntries(up).Any()) Directory.Delete(up);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }

    const string OldMark = ".apex-old-", NewMark = ".apex-new-";
    static readonly Regex Marked = new(@"\.apex-(old|new)-[0-9a-f]{32}$");
    static bool Cut(string p) => Marked.Match(p).Groups[1].Value == "new";

    // what a closed launcher left (call with the saves' gate held): work folders, what Place set aside, which comes back
    // when its place is empty and goes to the Recycle Bin when the new data is in it, and a copy cut short (Recycle Bin)
    internal static void Tidy(string docs)
    {
        Drop(WorkRoot(docs));
        var all = Of(docs);
        // (two mods with the same place: on a restore the later one's data is what stays; told once a start)
        foreach (var g in all.SelectMany(c => c.Paths.Select(p => (c.Mod, P: p))).GroupBy(x => x.P, StringComparer.OrdinalIgnoreCase).Where(g => g.Count() > 1))
            Engine.Log(new InvalidDataException($"save companion {string.Join(", ", g.Select(x => x.Mod))}: the same place {g.Key}; the last one's data wins on a restore"));
        foreach (var c in all)
            foreach (var p in c.Paths)
                try
                {
                    // (the folder above the first part with {key}, searched as deep as the path goes)
                    var parts = p.Split('/');
                    var at = Array.FindIndex(parts, s => s.Contains("{key}"));
                    var dir = Path.Combine([docs, .. parts[..at]]);
                    if (!Directory.Exists(dir)) continue;
                    var deep = new EnumerationOptions { RecurseSubdirectories = true, MaxRecursionDepth = parts.Length - at - 1, AttributesToSkip = FileAttributes.ReparsePoint };
                    // (copies cut short first: the place they were for is then judged by what is really in it)
                    foreach (var left in Directory.EnumerateFileSystemEntries(dir, "*.apex-*", deep).Where(o => Marked.IsMatch(o)).OrderBy(o => !Cut(o)).ToList())
                        if (Exists(left))
                        {
                            var place = Marked.Replace(left, "");
                            if (Cut(left) || Exists(place)) SaveCopies.Recycle(left); else MoveAny(left, place);
                        }
                }
                catch (Exception e) when (e is SetupException or IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }
}
