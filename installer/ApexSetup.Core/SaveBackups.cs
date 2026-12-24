using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace ApexSetup;

// What the player chose about backups of saves, in %LOCALAPPDATA%\Apex Launcher\backups.json: for every save, and for one
// (null: as every save). Keep and LimitGb only ever remove what the launcher made by itself.
public sealed class BackupTimes
{
    public bool? OnClose { get; set; }
    public bool? BeforePlay { get; set; }
    public bool? Daily { get; set; }
    public int? Keep { get; set; }
    public bool Off { get; set; } // (none by itself)
}

public sealed class BackupChoices
{
    public bool OnClose { get; set; }
    public bool BeforePlay { get; set; }
    public bool Daily { get; set; }
    public int Keep { get; set; } = 5;      // of each save
    public int LimitGb { get; set; } = 10;  // of all; 0: no limit
    public bool Check { get; set; } = true;
    public bool RememberMods { get; set; } = true;
    public Dictionary<string, string> Folders { get; set; } = new();    // the game's Documents folder -> where its backups go
    public Dictionary<string, BackupTimes> Saves { get; set; } = new(); // by save name

    static string FilePath => Path.Combine(Paths.Data, "backups.json");
    static readonly object Gate = new();

    // the choices as they are, or the error that kept them from being read (what removes backups must not go by the defaults)
    internal static BackupChoices Sure() { lock (Gate) return Read(); }

    static BackupChoices Read()
    {
        if (!File.Exists(FilePath)) return new();
        var c = JsonSerializer.Deserialize(File.ReadAllText(FilePath), SetupJson.Default.BackupChoices) ?? new();
        c.Folders = new(c.Folders ?? [], StringComparer.OrdinalIgnoreCase);
        c.Saves = new((c.Saves ?? []).Where(s => s.Value is not null), StringComparer.OrdinalIgnoreCase);
        (c.Keep, c.LimitGb) = (Math.Clamp(c.Keep, 1, 50), Math.Clamp(c.LimitGb, 0, 10_000));
        return c;
    }

    public static BackupChoices Load()
    {
        try { lock (Gate) return Read(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { Engine.Log(e); return new(); }
    }

    // (a file that can't be opened now is not written over; one that says nothing readable is)
    public static void Change(Action<BackupChoices> edit)
    {
        lock (Gate)
        {
            BackupChoices c;
            try { c = Read(); } catch (JsonException e) { Engine.Log(e); c = new(); }
            edit(c);
            Directory.CreateDirectory(Paths.Data);
            Fs.Retry(() => Fs.WriteAtomic(FilePath, JsonSerializer.Serialize(c, SetupJson.Default.BackupChoices)));
        }
    }

    // By the Documents folder's path, and by its id (Backups.IdFile), which moves with it: Windows moving Documents to
    // OneDrive or another drive keeps the choice. Never the choice of another Documents folder still there, a copy
    // carrying the same id.
    static string Key(string docs) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(docs));
    static bool IsId(string key) => key.StartsWith("id:", StringComparison.Ordinal);
    public string? FolderOf(string docs)
    {
        if (Folders.Count == 0 || docs.Length == 0) return null;
        if (Folders.GetValueOrDefault(Key(docs)) is { } f) return f;
        return Backups.IdOf(docs) is { } id && Folders.GetValueOrDefault("id:" + id) is { } g
            && !Folders.Any(o => !IsId(o.Key) && o.Value.Equals(g, StringComparison.OrdinalIgnoreCase) && Directory.Exists(o.Key)) ? g : null;
    }
    public void SetFolder(string docs, string? folder)
    {
        // (the choice under a path Documents has moved away from goes with it)
        if (FolderOf(docs) is { } was) foreach (var k in Folders.Where(o => !IsId(o.Key) && o.Value.Equals(was, StringComparison.OrdinalIgnoreCase) && !Directory.Exists(o.Key)).Select(o => o.Key).ToList()) Folders.Remove(k);
        foreach (var k in new[] { Key(docs), Backups.IdOf(docs) is { } id ? "id:" + id : null }.OfType<string>())
            if (folder is null) Folders.Remove(k); else Folders[k] = folder;
    }

    internal IEnumerable<string> Others(string docs) => Folders.Where(f => !IsId(f.Key) && !f.Key.Equals(Key(docs), StringComparison.OrdinalIgnoreCase)).Select(f => Path.TrimEndingDirectorySeparator(Path.GetFullPath(f.Value)));

    // what holds for one save
    public (bool OnClose, bool BeforePlay, bool Daily, int Keep) Of(string save) => Saves.GetValueOrDefault(save) is not { } s ? (OnClose, BeforePlay, Daily, Keep)
        : s.Off ? (false, false, false, Math.Clamp(s.Keep ?? Keep, 1, 50)) : (s.OnClose ?? OnClose, s.BeforePlay ?? BeforePlay, s.Daily ?? Daily, Math.Clamp(s.Keep ?? Keep, 1, 50));
}

public enum BackupMoment { Close, Play, Day }

// The backups themselves: what is written with a zip (why, its name, pinned: in the zip's own comment, so they go wherever
// the file goes; the mods that were on: a file inside), the ones the launcher makes by itself and how many of those stay,
// the folder, and zips taken to and brought from somewhere else. SaveCopies makes and restores them.
public static class SaveBackups
{
    public const string AutoClose = "auto-close", AutoPlay = "auto-play", AutoDay = "auto-day"; // a zip's Note
    // a save Run does not back up because it looks cut short: told as its health, not as a backup that failed
    public const string Incomplete = "The save {0} looks incomplete ({1}). If the game can't open it, restore a backup.";
    public const string ModsName = "apex-mods.txt"; // beside the save's files in the zip; no restore writes it out

    public static bool IsAuto(string? note) => note is AutoClose or AutoPlay or AutoDay;
    // made by the launcher by itself, and neither named nor pinned since
    public static bool IsOwn(SavePoint p) => p.Kind == CopyKind.Launcher && IsOwn(p.Note) && !p.Pinned && p.Label is null;
    static bool IsOwn(string? note) => IsAuto(note) || note is SaveCopies.BeforeClean or SaveCopies.BeforeRestore;

    // ---------- what a zip says ----------

    // the comment: why, then "name=", "pin" and "left=" (the mods whose data was left out, SaveCopies.Zip) lines (an older
    // launcher reads the whole as a note it does not know, and leaves the zip alone)
    internal static string Comment(string? note, string? label, bool pinned, IEnumerable<string>? left = null) =>
        string.Join('\n', new[] { note ?? "", label is { Length: > 0 } ? "name=" + label : null, pinned ? "pin" : null,
            left?.Any() == true ? "left=" + string.Join(", ", left) : null }.OfType<string>());

    internal static (string? Note, string? Label, bool Pinned, string? Left) Said(string? comment)
    {
        var lines = (comment ?? "").Split('\n');
        string? Line(string key) => lines.Skip(1).FirstOrDefault(l => l.StartsWith(key, StringComparison.Ordinal))?[key.Length..] is { Length: > 0 } v ? v : null;
        return (lines[0].Length > 0 ? lines[0] : null, Line("name="), lines.Skip(1).Contains("pin"), Line("left="));
    }

    // Its name and whether it is pinned, written over the comment at the zip's end: nothing before it is touched, and the
    // file's day stays.
    public static void Mark(SavePoint p, string? label, bool pinned)
    {
        Engine.CheckDry();
        if (p.Kind != CopyKind.Launcher) return;
        label = label?.Replace('\r', ' ').Replace('\n', ' ').Trim();
        if (label?.Length > 120) label = label[..120];
        lock (SaveCopies.Gate)
        {
            var day = File.GetLastWriteTimeUtc(p.Path);
            using (var f = new FileStream(p.Path, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            {
                var tail = new byte[Math.Min(f.Length, 22 + 65535)];
                f.Position = f.Length - tail.Length;
                f.ReadExactly(tail);
                var at = tail.Length - 22;
                // (the end record: its signature, and a comment that reaches exactly to the end of the file)
                while (at >= 0 && !(tail[at] == 0x50 && tail[at + 1] == 0x4B && tail[at + 2] == 5 && tail[at + 3] == 6 && (tail[at + 20] | tail[at + 21] << 8) == tail.Length - at - 22)) at--;
                if (at < 0) throw new SetupException("This backup is damaged.");
                var was = Said(Encoding.UTF8.GetString(tail, at + 22, tail.Length - at - 22));
                var text = Encoding.UTF8.GetBytes(Comment(was.Note, label, pinned, was.Left is { } l ? [l] : null));
                var end = new byte[2 + text.Length];
                (end[0], end[1]) = ((byte)text.Length, (byte)(text.Length >> 8));
                text.CopyTo(end, 2);
                var start = f.Length - tail.Length + at + 20;
                try
                {
                    f.Position = start;
                    f.Write(end);
                    f.SetLength(f.Position);
                    f.Flush(true);
                }
                catch (IOException)
                {
                    // (a write that failed halfway, a full disk: the end record as it was, so the backup still opens)
                    // shortcut: a power cut in the middle of these few bytes is not covered; a copy of the whole zip would be
                    f.Position = start;
                    f.Write(tail, at + 20, tail.Length - at - 20);
                    f.SetLength(f.Position);
                    throw;
                }
            }
            File.SetLastWriteTimeUtc(p.Path, day);
        }
    }

    // The mods the game loads, by file name; a merged file counts as the mods in it, so merging or splitting changes
    // nothing here.
    public static List<string> ModsNow(string docs)
    {
        var names = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
        try
        {
            var dir = Path.Combine(docs, "Mods", "Packages");
            if (Directory.Exists(dir))
                foreach (var f in Directory.EnumerateFiles(dir, "*.package", new EnumerationOptions { RecurseSubdirectories = true }))
                    if (ModMerge.OriginalsOf(docs, Path.GetRelativePath(docs, f)) is { } parts) foreach (var p in parts) names.Add(Path.GetFileName(p));
                    else names.Add(Path.GetFileName(f));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        return [.. names];
    }

    // the mods that were on that day and are not now; empty too when the zip does not say
    public static List<string> MissingMods(string docs, SavePoint p)
    {
        if (p.Kind != CopyKind.Launcher) return [];
        try
        {
            using var z = ZipFile.OpenRead(p.Path);
            if (z.Entries.FirstOrDefault(IsMods) is not { Length: < 16 << 20 } e) return [];
            using var r = new StreamReader(e.Open(), Encoding.UTF8);
            var now = ModsNow(docs).ToHashSet(StringComparer.OrdinalIgnoreCase);
            return r.ReadToEnd().Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).Where(m => !now.Contains(m)).ToList();
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { Engine.Log(e); return []; }
    }

    internal static bool IsMods(ZipArchiveEntry e) => e.Name == ModsName && e.FullName.Count(c => c is '/' or '\\') == 1;

    // every file in it is read and compared with its checksum, and it has a world; why not, as a SetupException
    public static void Verify(SavePoint p, CancellationToken ct = default)
    {
        try
        {
            using var z = ZipFile.OpenRead(p.Path);
            var buf = new byte[1 << 16];
            foreach (var e in z.Entries)
            {
                using var s = e.Open();
                var crc = 0u;
                for (int n; (n = s.Read(buf)) > 0;) { ct.ThrowIfCancellationRequested(); crc = Crc(crc, buf.AsSpan(0, n)); }
                if (crc != e.Crc32) throw new InvalidDataException(e.FullName);
            }
            if (!z.Entries.Any(e => e.Name.EndsWith(".nhd", StringComparison.OrdinalIgnoreCase))) throw new InvalidDataException("no world file");
        }
        catch (InvalidDataException e) { Engine.Log(e); throw new SetupException("This backup is damaged."); }
    }

    static readonly uint[] CrcTable = Enumerable.Range(0, 256).Select(i => { var c = (uint)i; for (var k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ c >> 1 : c >> 1; return c; }).ToArray();
    internal static uint Crc(uint crc, ReadOnlySpan<byte> data)
    {
        crc = ~crc;
        foreach (var b in data) crc = CrcTable[(byte)(crc ^ b)] ^ crc >> 8;
        return ~crc;
    }

    // ---------- the ones the launcher makes by itself ----------

    // the saves with a backup due: chosen for that moment, and changed since their newest one. With none yet, when the game
    // closes only one played lately (the first time must not copy every old save)
    public static List<Save> Due(string docs, BackupMoment moment)
    {
        var c = BackupChoices.Load();
        bool Chosen(Save s) { var of = c.Of(s.Name); return moment switch { BackupMoment.Close => of.OnClose, BackupMoment.Play => of.BeforePlay, _ => of.Daily }; }
        var due = Saves.List(docs).Where(Chosen).ToList();
        if (due.Count == 0) return due;
        // (only zips that open count: a damaged newest one protects nothing; by when each was written, in UTC)
        // (nor one written while the clock was ahead of now: it would stop every backup until the clock caught up)
        var newest = SaveCopies.Zips(docs, _ => true).Where(z => !Ahead(z.Point)).GroupBy(z => z.Name, StringComparer.OrdinalIgnoreCase).ToDictionary(g => g.Key, g => g.Max(z => z.Point.Made), StringComparer.OrdinalIgnoreCase);
        return due.Where(s => !newest.TryGetValue(s.Name, out var last) ? moment != BackupMoment.Close || s.LastPlayed > DateTime.Now.AddDays(-1)
                              : last < s.LastPlayed.ToUniversalTime() && (moment != BackupMoment.Day || last.ToLocalTime().Date < DateTime.Today)).ToList();
    }

    // One after the other, never while the game runs (it would be writing them). The saves that got one; a save that could
    // not be backed up does not stop the rest, and the last reason comes back.
    public static (List<Save> Made, Exception? Error) Run(string docs, BackupMoment moment, Action<Save, int, int>? say = null, CancellationToken ct = default)
    {
        var made = new List<Save>();
        if (Engine.DryRun) return (made, null);
        Exception? error = null;
        try
        {
            var due = Due(docs, moment);
            for (var i = 0; i < due.Count && !ct.IsCancellationRequested && !Games.IsRunning(); i++)
            {
                say?.Invoke(due[i], i, due.Count);
                try
                {
                    lock (SaveCopies.Gate)
                    {
                        if (!Directory.Exists(due[i].Dir)) continue;
                        // (one the game left cut short would only push a good one out; the player is told, backups of it stop)
                        if (SaveHealth.Incomplete(SaveInfo.FilesOf(due[i].Dir)) is { } why)
                        {
                            error ??= new SetupException(Incomplete, due[i].Name, why); // (a backup that failed is the one to tell)
                            continue;
                        }
                        Saves.Backup(due[i], docs, moment switch { BackupMoment.Close => AutoClose, BackupMoment.Play => AutoPlay, _ => AutoDay }, ct);
                    }
                    made.Add(due[i]);
                }
                catch (OperationCanceledException) { break; }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or InvalidDataException) { Engine.Log(e); error = e; }
            }
            foreach (var s in made) SaveCopies.Thin(docs, s);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); error = e; }
        return (made, error);
    }

    // What goes so the choices hold: of a save, the launcher's own past the newest ones; then, while the launcher's own pass
    // the limit together, the oldest of them. Never one the player made, named or pinned, nor a save's newest, nor the one
    // holding its newest play (made before going back to an older point, it is older than the zips made after it).
    public static List<SavePoint> Extra(string docs, Save s, int keepOwn, long? limit = null)
    {
        var c = BackupChoices.Sure();
        // (one written while the clock was ahead of now comes after the rest: the zip just made is never the oldest; two written
        // in one clock tick go by the time in their names)
        var all = SaveCopies.Zips(docs, _ => true).OrderBy(z => Ahead(z.Point)).ThenByDescending(z => z.Point.Made).ThenByDescending(z => z.Point.When).ToList();
        static bool Free(SavePoint p) => IsOwn(p);
        var newest = all.GroupBy(z => z.Name, StringComparer.OrdinalIgnoreCase).SelectMany(g => new[] { g.First().Point.Path, g.MaxBy(z => z.Point.Saved).Point.Path }).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var mine = all.Where(z => z.Name.Equals(s.Name, StringComparison.OrdinalIgnoreCase)).Select(z => z.Point).ToList();
        var go = mine.Where(p => Free(p) && !IsAuto(p.Note)).Skip(keepOwn).Concat(mine.Where(p => Free(p) && IsAuto(p.Note)).Skip(c.Of(s.Name).Keep))
            .Where(p => !newest.Contains(p.Path)).ToList();
        limit ??= c.LimitGb == 0 ? long.MaxValue : (long)c.LimitGb << 30;
        var used = all.Where(z => Free(z.Point)).Sum(z => z.Point.Stored) - go.Sum(p => p.Stored);
        foreach (var (_, p) in Enumerable.Reverse(all))
        {
            if (used <= limit) break;
            if (!Free(p) || go.Contains(p) || newest.Contains(p.Path)) continue;
            go.Add(p);
            used -= p.Stored;
        }
        return go;
    }

    // written later than now by the clock: it went back since
    static bool Ahead(SavePoint p) => p.Made > DateTime.UtcNow.AddMinutes(5);

    // (a USB drive has no Recycle Bin)
    static void Remove(SavePoint p) { if (HasBin(p.Path)) SaveCopies.Recycle(p.Path); else if (Directory.Exists(p.Path)) Directory.Delete(p.Path, true); else File.Delete(p.Path); }
    internal static void RemoveOwn(SavePoint p) { if (HasBin(p.Path)) SaveCopies.RecycleOwn(p.Path); else File.Delete(p.Path); }
    public static bool HasBin(string path)
    {
        try { return new DriveInfo(Path.GetPathRoot(Path.GetFullPath(path))!).DriveType == DriveType.Fixed; }
        catch (Exception e) when (e is ArgumentException or IOException or UnauthorizedAccessException) { return false; }
    }

    public static void Delete(IEnumerable<SavePoint> points)
    {
        Engine.CheckDry();
        lock (SaveCopies.Gate) foreach (var p in points.Where(CanDelete).ToList()) { if (p.Kind == CopyKind.Game) Engine.CheckWritable(); Remove(p); }
    }
    // a zip, and the game's previous version of a save that is gone (one of a save that is there is the game's to keep)
    public static bool CanDelete(SavePoint p) => p.Kind == CopyKind.Launcher || p.Kind == CopyKind.Game && p.Path.EndsWith(".sims3.backup", StringComparison.OrdinalIgnoreCase) && !Directory.Exists(p.Path[..^7]);

    // ---------- the folder ----------

    // Every backup copied to the other folder and compared there first; only then do they leave the old one. One that
    // fails, or a stop, leaves them all where they were. folder null: the launcher's own in Documents. leave: the folder of now
    // is known to be out of reach, so only the choice changes. Returns how many stayed in the old folder as well (in use
    // there, so not removed: they are copies of the ones moved).
    public static int MoveTo(string docs, string? folder, Action<int, int>? say = null, CancellationToken ct = default, bool leave = false)
    {
        Engine.CheckDry();
        lock (SaveCopies.Gate)
        {
            string from = Path.GetFullPath(Saves.BackupDir(docs)), to = Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder ?? Saves.OwnBackupDir(docs)));
            if (from.Equals(to, StringComparison.OrdinalIgnoreCase)) return 0;
            foreach (var game in new[] { Path.Combine(docs, "Saves"), Path.Combine(docs, "Mods") })
                if ((to + Path.DirectorySeparatorChar).StartsWith(Path.GetFullPath(game) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) throw new SetupException("Choose a folder the game does not use.");
            if (BackupChoices.Sure().Others(docs).Any(f => f.Equals(to, StringComparison.OrdinalIgnoreCase))) throw new SetupException("Another game already keeps its backups in this folder. Choose another folder.");
            // (nor another game's own folder in Backups, which has no choice of its own to be found by)
            if ((to + Path.DirectorySeparatorChar).StartsWith(Path.GetFullPath(Backups.Root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)
                && !to.Equals(Path.GetFullPath(Saves.OwnBackupDir(docs)), StringComparison.OrdinalIgnoreCase)) throw new SetupException("Another game already keeps its backups in this folder. Choose another folder.");
            var reach = Directory.Exists(from);
            if (!reach && !leave && BackupChoices.Load().FolderOf(docs) is not null) throw new SetupException("The backup folder isn't available: {0}", from);
            var zips = SaveCopies.ZipFiles(docs).Select(z => z.Path).ToList();
            Directory.CreateDirectory(to);
            // (the same folder by another path, a link or a mapped drive: nothing to move, and nothing may be removed)
            var probe = Path.Combine(to, Guid.NewGuid().ToString("N") + ".apex");
            File.WriteAllText(probe, "");
            try
            {
                if (File.Exists(Path.Combine(from, Path.GetFileName(probe)))) { BackupChoices.Change(c => c.SetFolder(docs, folder is null ? null : to)); return 0; }
                // (zips already in it, in the folder older versions used when that is the one chosen: they stay as they are,
                // neither copied onto themselves nor removed)
                zips = zips.Where(z => !File.Exists(Path.Combine(Path.GetDirectoryName(z)!, Path.GetFileName(probe)))).ToList();
            }
            finally { File.Delete(probe); }
            var done = new List<string>();
            var held = new List<string>();
            var aside = new List<(string Was, string Now)>(); // (a different zip of the same name already there, kept until the move holds)
            try
            {
                for (var i = 0; i < zips.Count; i++)
                {
                    ct.ThrowIfCancellationRequested();
                    say?.Invoke(i, zips.Count);
                    var there = Path.Combine(to, Path.GetFileName(zips[i]));
                    if (File.Exists(there) && SaveCopies.Sha(there) == SaveCopies.Sha(zips[i])) continue;
                    // (two zips of one name moving here, from the folder and the one older versions used: the second stays
                    // where it is, listed from there)
                    if (done.Contains(there, StringComparer.OrdinalIgnoreCase)) { held.Add(zips[i]); continue; }
                    // (the same backup, its name or pin changed since an earlier copy was left there: the one listed now wins)
                    if (File.Exists(there)) { var away = there + ".was-" + Guid.NewGuid().ToString("N")[..8]; File.Move(there, away); aside.Add((there, away)); }
                    // (under another name until it is whole: one cut short would stand in the way of the next try)
                    var part = there + ".part";
                    try
                    {
                        File.Copy(zips[i], part, true);
                        if (SaveCopies.Sha(part) != SaveCopies.Sha(zips[i])) throw new IOException("a copied backup did not read back as written");
                        File.Move(part, there);
                    }
                    catch { try { File.Delete(part); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); } throw; }
                    done.Add(there);
                }
                ct.ThrowIfCancellationRequested();
                BackupChoices.Change(c => c.SetFolder(docs, folder is null ? null : to));
            }
            catch
            {
                foreach (var f in done) try { File.Delete(f); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
                foreach (var (was, now) in aside) try { File.Move(now, was, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
                throw;
            }
            foreach (var (_, now) in aside) try { SaveCopies.RecycleOwn(now); } catch (Exception e) when (e is SetupException or IOException or UnauthorizedAccessException) { Engine.Log(e); }
            var stayed = 0;
            stayed += held.Count;
            foreach (var zip in zips.Except(held)) try { File.Delete(zip); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); stayed++; }
            try { if (Directory.Exists(from) && !Directory.EnumerateFileSystemEntries(from).Any()) Directory.Delete(from); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            return stayed;
        }
    }

    // ---------- to and from somewhere else ----------

    public static void Export(SavePoint p, string to)
    {
        Engine.CheckDry();
        // (the save as it is takes mods' data along; the game's previous version is older than that data)
        if (p.Kind == CopyKind.Now) { SaveCopies.Zip(p.Path, to, null, overwrite: true, companions: SaveCompanions.Files(SaveCopies.DocsOfSave(p.Path), Path.GetFileNameWithoutExtension(p.Path))); return; }
        if (p.Kind != CopyKind.Launcher) { SaveCopies.Zip(p.Path, to, null, overwrite: true); return; }
        if (Path.GetFullPath(to).Equals(Path.GetFullPath(p.Path), StringComparison.OrdinalIgnoreCase)) return;
        var part = to + ".part";
        try
        {
            File.Copy(p.Path, part, true);
            if (SaveCopies.Sha(part) != SaveCopies.Sha(p.Path)) throw new IOException("a copied backup did not read back as written");
            File.Move(part, to, true);
        }
        catch { try { File.Delete(part); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { } throw; }
    }

    // A zip with one save folder in it, from this launcher or not, as a save of its own (a taken name gets the next number).
    public static Save Import(string docs, string zip, CancellationToken ct = default)
    {
        Engine.CheckWritable();
        string top, name;
        try
        {
            using var z = ZipFile.OpenRead(zip);
            var worlds = z.Entries.Where(e => e.Name.EndsWith(".nhd", StringComparison.OrdinalIgnoreCase) && !SaveCompanions.IsCompanion(e.FullName)).Select(e => e.FullName.Replace('\\', '/')).Select(n => n[..(n.LastIndexOf('/') + 1)]).Distinct().ToList();
            // (a copy of the save inside its own folder is part of it)
            worlds.RemoveAll(w => worlds.Any(o => o.Length > 0 && w.Length > o.Length && w.StartsWith(o, StringComparison.Ordinal)));
            if (worlds.Count == 0) throw new SetupException("There is no save in this file.");
            if (worlds.Count > 1) throw new SetupException("This file has more than one save. Put each one in its own zip.");
            top = worlds[0];
            name = top.TrimEnd('/') is { Length: > 0 } dir ? dir[(dir.LastIndexOf('/') + 1)..] : Path.GetFileNameWithoutExtension(zip);
        }
        catch (InvalidDataException e) { Engine.Log(e); throw new SetupException("This file can't be opened. Choose a .zip file."); }
        foreach (var end in new[] { ".backup", ".sims3" }) if (name.EndsWith(end, StringComparison.OrdinalIgnoreCase)) name = name[..^end.Length];
        // (a save's files at the zip's top: all of it but mods' data, which FromZip puts in their place)
        var made = SaveCopies.Bring(docs, name, to => SaveCopies.Unzip(zip, to, ct, top.Length > 0 ? top : null));
        SaveCopies.Companions(() => SaveCompanions.FromZip(docs, zip, made.Name, false, ct));
        return made;
    }
}
