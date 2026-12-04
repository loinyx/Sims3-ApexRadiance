namespace ApexSetup;

// Everything the launcher keeps aside, in one folder outside the game's Mods: Documents\Apex Launcher\Backups (or the
// folder chosen in Settings), one folder per game Documents folder, and in it a folder for each kind. Older versions kept
// these next to the game's own folders: Move takes them over once, and what could not move stays readable where it was.
public static class Backups
{
    public const string SaveBackups = "Save backups", SavesKept = "Saves kept", ModsOff = "Mods turned off", Merges = "Merges",
        GameSettings = "Game settings", GameCaches = "Game caches";

    // (a launcher on a data folder of its own, a test or a sandbox, keeps them there: never in the player's Documents; the
    // administrator window of another account uses the signed-in player's, as Paths does)
    static readonly string PlayersLocal = Scan.PlayerShellFolder("Local AppData") ?? Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
    static bool Sandbox => Environment.GetEnvironmentVariable("APEX_LAUNCHER_LOCALAPPDATA") is { Length: > 0 }
        || !Path.TrimEndingDirectorySeparator(Path.GetFullPath(Paths.LocalAppData)).Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(PlayersLocal)), StringComparison.OrdinalIgnoreCase);
    static string DefaultRoot => Sandbox ? Path.Combine(Paths.Data, "Backups")
        : Path.Combine(Scan.PlayerShellFolder("Personal") ?? Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "Apex Launcher", "Backups");

    static (string For, string Root)? _root; // (by data folder: tests and a sandbox change it)
    public static string? Pinned { get; set; } // (a test run's own folder: never the player's Documents)
    public static string Root => Pinned ?? (_root is { } r && r.For == Paths.LocalAppData ? r.Root
        : (_root = (Paths.LocalAppData, LauncherSettings.Load().BackupsDir is { Length: > 0 } d ? d : DefaultRoot)).Value.Root);
    public static bool Chosen => LauncherSettings.Load().BackupsDir is { Length: > 0 };
    public static void Reload() { _root = null; lock (Known) Claimed.Clear(); }
    // every folder save backups may be in: the Backups folder and each game's chosen one
    internal static IEnumerable<string> Places() => [Root, .. BackupChoices.Load().Folders.Values.Where(v => v is { Length: > 0 })];

    // The game's folder in it, found by the Documents folder's own identity: a small "Apex Launcher.id" in it, the same id
    // in the folder it owns. A Documents folder renamed, or swapped with another one by name (a player who keeps one per
    // game), keeps its own backups. The first is "The Sims 3" (with the parent's name when it is not the usual Electronic
    // Arts), another one "The Sims 3 (2)"; a folder older versions filled has no id yet and goes to the first that asks.
    public const string IdFile = "Apex Launcher.id";
    static readonly Dictionary<string, string> Claimed = new(StringComparer.OrdinalIgnoreCase); // (by Documents folder and Root)
    public static string Of(string docs)
    {
        var full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(docs));
        var root = Root;
        lock (Known)
        {
            if (Claimed.TryGetValue(full + "|" + root, out var had)) return had;
            var dir = Claim(full, root, out var sure);
            if (!sure) return dir;
            Claimed[full + "|" + root] = dir;
            Known[dir] = full;
            return dir;
        }
    }

    // an id file: the id, and in a Backups folder's also the Documents folder that owns it
    static string[]? IdLines(string dir)
    {
        try { return File.Exists(Path.Combine(dir, IdFile)) ? File.ReadAllLines(Path.Combine(dir, IdFile)).Select(l => l.Trim()).ToArray() : null; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }
    static string? IdIn(string dir) => IdLines(dir) is [var id, ..] && id.Length > 0 ? id : null;
    static bool SamePath(string a, string b) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(a)).Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(b)), StringComparison.OrdinalIgnoreCase);

    // a Documents folder the launcher has claimed a Backups folder for (read only)
    public static bool Has(string docs) => IdIn(docs) is not null;
    internal static string? IdOf(string docs) => IdIn(docs);

    // (sure: false when the Documents folder's id can't be read now; nothing is written then, and the next call tries again)
    static string Claim(string full, string root, out bool sure)
    {
        var parent = Path.GetFileName(Path.GetDirectoryName(full)) ?? "";
        var name = Path.GetFileName(full) + (parent.Equals("Electronic Arts", StringComparison.OrdinalIgnoreCase) || parent.Length == 0 ? "" : $" ({parent})");
        sure = true;
        string? id;
        try
        {
            string[] lines = [];
            var file = Path.Combine(full, IdFile);
            if (File.Exists(file)) Fs.Retry(() => lines = File.ReadAllLines(file));
            id = lines is [var first, ..] && first.Trim().Length > 0 ? first.Trim() : null;
        }
        // (an id held by another program: a new one written over it would part the folder from its backups for good)
        // Only the folder that names this one as its owner is sure to be its own: the plain name may be another's.
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            Engine.Log(e);
            sure = false;
            if (Directory.Exists(root))
                foreach (var d in Directory.EnumerateDirectories(root))
                    if (IdLines(d) is [_, var o, ..] && o.Length > 0 && SamePath(o, full)) return d;
            throw new SetupException("The launcher can't read {0} right now. Close the program that uses it, then try again.", Path.Combine(full, IdFile));
        }
        if (id is { Length: > 0 } && Directory.Exists(root))
            foreach (var d in Directory.EnumerateDirectories(root))
            {
                if (!id.Equals(IdIn(d), StringComparison.OrdinalIgnoreCase)) continue;
                var owner = IdLines(d) is [_, var o, ..] && o.Length > 0 ? o : null;
                // (a copy of a Documents folder carries the id of the one it was copied from: while that one is still there
                // with it, the copy is another folder and gets an id of its own)
                if (owner is not null && !SamePath(owner, full) && IdIn(owner) is { } there && there.Equals(id, StringComparison.OrdinalIgnoreCase)) { id = null; break; }
                if ((owner is null || !SamePath(owner, full)) && !Engine.DryRun)
                    try { File.WriteAllLines(Path.Combine(d, IdFile), [id, full]); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
                return d;
            }
        // (nothing is written for a Documents folder that is not there, nor in a test run: the plain name then)
        if (!Directory.Exists(full) || Engine.DryRun) return Path.Combine(root, name);
        for (var n = 1; ; n++)
        {
            var dir = Path.Combine(root, n == 1 ? name : $"{name} ({n})");
            var lines = IdLines(dir);
            if (lines is [{ Length: > 0 }, ..] || lines is null && File.Exists(Path.Combine(dir, IdFile)))
            {
                // (a Documents folder whose id file was lost finds its folder again by the owner written there)
                if (id is null && lines is [var had, var owner, ..] && SamePath(owner, full))
                {
                    try { File.WriteAllText(Path.Combine(full, IdFile), had); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
                    return dir;
                }
                continue; // (another Documents folder's, or one whose id can't be read now)
            }
            try
            {
                id ??= Guid.NewGuid().ToString("N");
                Directory.CreateDirectory(dir);
                File.WriteAllLines(Path.Combine(dir, IdFile), [id, full]);
                if (IdIn(full) != id) File.WriteAllText(Path.Combine(full, IdFile), id);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); } // (by its name, unclaimed)
            return dir;
        }
    }
    public static string Of(string docs, string kind) => Path.Combine(Of(docs), kind);

    // the Documents folder whose folder this is (a mod turned off is found from its path alone)
    static readonly Dictionary<string, string> Known = new(StringComparer.OrdinalIgnoreCase);
    public static string? DocsOf(string path)
    {
        var p = Path.GetFullPath(path);
        lock (Known)
            foreach (var (dir, docs) in Known)
                if (p.StartsWith(dir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) return docs;
        return null;
    }

    // the folders older versions used, and where each goes now (merges move whole, in ModMerge; saves kept out of the game
    // whole, in Move)
    public static List<(string From, string To)> OldPlaces(string docs) =>
    [
        (Path.Combine(docs, "Saves backups (Apex Launcher)"), Of(docs, SaveBackups)),
        (Path.Combine(docs, "Mods", "Disabled (Apex Launcher)"), Of(docs, ModsOff)),
        (Path.Combine(docs, "Apex Radiance", "game settings"), Of(docs, GameSettings)),
    ];

    // each folder in a folder moved whole (a save is never split between two places); returns the folders that stay
    internal static List<string> MoveWhole(string from, string to)
    {
        var left = new List<string>();
        if (!Directory.Exists(from) || SamePath(from, to)) return left;
        foreach (var d in Directory.GetDirectories(from))
        {
            var there = Path.Combine(to, Path.GetFileName(d));
            try
            {
                if (Directory.Exists(there)) { left.Add(d); continue; }
                Directory.CreateDirectory(to);
                Fs.Retry(() => Directory.Move(d, there));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); left.Add(d); }
        }
        try { if (!Directory.EnumerateFileSystemEntries(from).Any()) Directory.Delete(from); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        return left;
    }

    // Moves what older versions kept into the Backups folder, file by file (a file of the same name there is never replaced:
    // that one stays). Nothing is deleted. Returns the files that stay where they were.
    public static List<string> Move(string docs, Func<string, bool>? skip = null)
    {
        var left = new List<string>();
        foreach (var (from, to) in OldPlaces(docs))
        {
            if (!Directory.Exists(from)) continue;
            // (the save backups moved to a folder of the player's own choice stay there)
            if (from.EndsWith("Saves backups (Apex Launcher)", StringComparison.Ordinal) && BackupChoices.Load().FolderOf(docs) is not null) continue;
            left.AddRange(MoveTree(from, to, skip));
        }
        left.AddRange(MoveWhole(Path.Combine(docs, SaveCopies.StoredName), SaveCopies.StoredDir(docs)));
        // the cache copies older versions kept for every game in one folder: each goes to the game its docs.txt names (one
        // dropped, or of another game, stays)
        foreach (var caches in new[] { Path.Combine(Paths.Data, "cache-backup"), Path.Combine(Root, GameCaches) })
            if (Directory.Exists(caches) && !File.Exists(Path.Combine(caches, "dropped")))
                foreach (var d in Directory.GetDirectories(caches))
                    try
                    {
                        if (File.Exists(Path.Combine(d, "dropped")) || !File.Exists(Path.Combine(d, "docs.txt"))
                            || !SamePath(File.ReadAllText(Path.Combine(d, "docs.txt")).Trim(), docs)) continue;
                        left.AddRange(MoveTree(d, Path.Combine(Of(docs, GameCaches), Path.GetFileName(d)), skip));
                    }
                    catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException) { Engine.Log(e); }
        return left;
    }

    // (keep: files left where they are without being counted)
    internal static List<string> MoveTree(string from, string to, Func<string, bool>? skip = null, Func<string, bool>? keep = null)
    {
        var left = new List<string>();
        // the whole folder at once when it can (same drive, nothing there yet)
        if (!Directory.Exists(to) && skip is null && keep is null)
        {
            try { Directory.CreateDirectory(Path.GetDirectoryName(to)!); Fs.Retry(() => Directory.Move(from, to)); return left; }
            catch (IOException) { } // (another drive, or a file held open: file by file)
            catch (UnauthorizedAccessException) { }
        }
        foreach (var f in Directory.EnumerateFiles(from, "*", new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true, AttributesToSkip = 0 }).ToList())
        {
            var there = Path.Combine(to, Path.GetRelativePath(from, f));
            if (keep?.Invoke(f) == true) continue;
            if (File.Exists(there) || skip?.Invoke(f) == true) { left.Add(f); continue; }
            try { Directory.CreateDirectory(Path.GetDirectoryName(there)!); Fs.Retry(() => File.Move(f, there)); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); left.Add(f); }
        }
        // the folders it emptied
        foreach (var d in Directory.EnumerateDirectories(from, "*", SearchOption.AllDirectories).OrderByDescending(d => d.Length).Append(from))
            try { if (!Directory.EnumerateFileSystemEntries(d).Any()) Directory.Delete(d); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        return left;
    }

    // the folder a pick of the player's means: the one picked when it is empty or the usual one, else a folder of the
    // launcher's own in it (a folder holding other things is never filled loose)
    public static string Target(string picked)
    {
        var full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(picked));
        bool Empty() { try { return !Directory.Exists(full) || !Directory.EnumerateFileSystemEntries(full).Any(); } catch (IOException) { return false; } catch (UnauthorizedAccessException) { return false; } }
        return full.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(DefaultRoot)), StringComparison.OrdinalIgnoreCase) || Empty() ? full : Path.Combine(full, "Apex Launcher backups");
    }

    // the whole Backups folder to another one chosen by the player, file by file; returns the files that stayed
    public static List<string> MoveRoot(string to, IEnumerable<string> games)
    {
        Engine.CheckWritable();
        var (from, there) = (Path.TrimEndingDirectorySeparator(Path.GetFullPath(Root)), Path.TrimEndingDirectorySeparator(Path.GetFullPath(to)));
        bool Under(string a, string b) => (a + Path.DirectorySeparatorChar).StartsWith(b + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
        if (there.Equals(from, StringComparison.OrdinalIgnoreCase)) return []; // (the folder it is in already: nothing to do)
        if (Under(there, from) || Under(from, there)) throw new SetupException("Choose a folder outside the Backups folder.");
        foreach (var docs in games)
            foreach (var game in new[] { Path.Combine(docs, "Saves"), Path.Combine(docs, "Mods") })
                if (Under(there, Path.GetFullPath(game))) throw new SetupException("Choose a folder the game does not use.");
        // (saves kept out of the game stay on their game's drive and move whole, after the rest)
        var games2 = games.ToList();
        var kept = games2.ToDictionary(d => d, SaveCopies.StoredDir, StringComparer.OrdinalIgnoreCase);
        bool Kept(string f) => kept.Values.Any(k => f.StartsWith(Path.GetFullPath(k) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase));
        // (no save backup is written or thinned while its folder moves)
        lock (SaveCopies.Gate) return Moved(from, there, games2, kept, Kept);
    }

    static List<string> Moved(string from, string there, List<string> games2, Dictionary<string, string> kept, Func<string, bool> Kept)
    {
        var left = new List<string>();
        var moved = new List<string>();
        var made = !Directory.Exists(there);
        // (what was there before is not the launcher's to take back)
        var before = made ? [] : Directory.EnumerateFiles(there, "*", new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true, AttributesToSkip = 0 }).ToHashSet(StringComparer.OrdinalIgnoreCase);
        Directory.CreateDirectory(there);
        if (Directory.Exists(from))
            foreach (var d in Directory.GetDirectories(from))
            {
                left.AddRange(MoveTree(d, Path.Combine(there, Path.GetFileName(d)), keep: Kept));
                moved.Add(Path.GetFileName(d));
            }
        // (a file in use: everything goes back and the folder stays as it was, nothing left behind out of sight)
        if (left.Count > 0)
        {
            var stuck = new List<string>();
            foreach (var n in moved) stuck.AddRange(MoveTree(Path.Combine(there, n), Path.Combine(from, n), keep: before.Contains));
            try { if (made && !Directory.EnumerateFileSystemEntries(there).Any()) Directory.Delete(there); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
            // (the setting stays on the old folder: the files that could not go back are told, never left out of sight)
            if (stuck.Count > 0) throw new SetupException("{0} files could not be put back after the move stopped. They are in {1}.", stuck.Count.ToString(), there);
            throw left.Count == 1 ? new SetupException("A file is in use, so nothing was moved. Close what uses it and try again.")
                : new SetupException("{0} files are in use, so nothing was moved. Close what uses them and try again.", left.Count.ToString());
        }
        var s = LauncherSettings.Load();
        s.BackupsDir = there.Equals(Path.GetFullPath(DefaultRoot), StringComparison.OrdinalIgnoreCase) ? null : there;
        s.Save();
        Reload();
        lock (Known) { Known.Clear(); Claimed.Clear(); }
        foreach (var docs in games2) left.AddRange(MoveWhole(kept[docs], SaveCopies.StoredDir(docs)));
        return left;
    }
}
