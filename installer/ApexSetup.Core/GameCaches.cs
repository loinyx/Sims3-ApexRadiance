namespace ApexSetup;

public enum CacheGroup { CreateASim, Scripts, Worlds, Thumbnails, Online, ErrorLogs, Downloads, Leftovers, ContentBackups }
public sealed record CacheFile(string Path, string Rel, long Size, CacheGroup Group, DateTime When = default);

// The cache files The Sims 3 rebuilds by itself in Documents. Clearing them is the community's first answer to CAS or
// thumbnail glitches and slow loads after mods change. Clean moves them to the game's Backups folder (never deletes): the copy
// is kept until that game's next start that ends normally (SessionHistory.Add), and Restore puts it back.
public static class GameCaches
{
    // Each was seen in a real Documents folder; the list is the one Mod The Sims' and NRaas' "delete your caches" guides give.
    // DCCache's .dbc files are left out on purpose: they hold the game's installed store content, not a cache. TS3W.exe reads
    // only dcdb*.*bc there, beside dcc.ent and missingdeps.idx, which it builds again.
    static readonly (string Name, CacheGroup Group)[] RootFiles =
    [
        ("CASPartCache.package", CacheGroup.CreateASim),       // CAS parts index, rebuilt at start
        ("compositorCache.package", CacheGroup.CreateASim),    // composited textures
        ("scriptCache.package", CacheGroup.Scripts),           // compiled script cache
        ("simCompositorCache.package", CacheGroup.CreateASim), // composited Sim textures
        ("socialCache.package", CacheGroup.Online),            // social network cache
        ("DCCache/dcc.ent", CacheGroup.Downloads),             // the downloaded content's entitlement list, read again from the .dbc files
        ("DCCache/missingdeps.idx", CacheGroup.Downloads),     // content whose dependencies are missing, worked out again at start
        ("SavedSims/Downloadedsims.index", CacheGroup.Downloads), // the downloaded Sims' index of Create a Sim
    ];
    // (folder, pattern): every file in them is rebuilt or downloaded again
    static readonly (string Dir, string Pattern, CacheGroup Group)[] Folders =
    [
        ("WorldCaches", "*.package", CacheGroup.Worlds),    // one <world>_objects/_sims pair per world played, rebuilt on the next load of that world
        ("Thumbnails", "*.package", CacheGroup.Thumbnails), // CAS, object and downloads thumbnails
        ("FeaturedItems", "*", CacheGroup.Online),          // store thumbnails the game downloads again (some guides only; unverified that it matters)
        ("IGACache", "*", CacheGroup.Online),               // in-game advertising cache (empty on most installs)
        ("DCCache", "*.dbc.tmp", CacheGroup.Leftovers),     // a content database written half way when the game closed; never read (it reads dcdb*.*bc)
        ("DCBackup", "*.package", CacheGroup.ContentBackups), // the content installer's copies; ccmerged.package is kept (NeverCleared)
        ("", "*.log", CacheGroup.ErrorLogs),                // the game's and its launcher's logs, written again
    ];
    // never cleared: the merged store content the game reads, and the log Health reads the graphics card from
    static readonly string[] NeverCleared = ["ccmerged.package", "DeviceConfig.log"];
    // what one click clears: every cache the game rebuilds. The error logs are cleared only when chosen.
    static readonly CacheGroup[] OneClick = [CacheGroup.CreateASim, CacheGroup.Scripts, CacheGroup.Worlds, CacheGroup.Thumbnails, CacheGroup.Online,
        CacheGroup.Downloads, CacheGroup.Leftovers];

    // (one per Documents folder: a normal game of one install never drops, or puts back, another one's copy)
    public static string BackupRoot(string docs) => ApexSetup.Backups.Of(docs, ApexSetup.Backups.GameCaches);
    // the error a clean stopped half way throws when a cache it moved could not go back
    public const string LeftInCopy = "Some caches could not go back and stay in the copy. Put the caches back returns them.";

    // groups: what to list (null: what one click clears)
    public static List<CacheFile> List(string docs, IReadOnlyCollection<CacheGroup>? groups = null)
    {
        groups ??= OneClick;
        var list = new List<CacheFile>();
        void Add(string p, CacheGroup g) { try { var i = new FileInfo(p); list.Add(new(p, Path.GetRelativePath(docs, p), i.Length, g, i.LastWriteTime)); } catch (IOException) { } }
        foreach (var (name, g) in RootFiles.Where(x => groups.Contains(x.Group)))
            if (Path.Combine(docs, name) is var f && File.Exists(f)) Add(f, g);
        foreach (var (dir, pattern, g) in Folders.Where(x => groups.Contains(x.Group)))
            if (Path.Combine(docs, dir) is var d && Directory.Exists(d))
                try { foreach (var f in Directory.EnumerateFiles(d, pattern)) if (!NeverCleared.Contains(Path.GetFileName(f), StringComparer.OrdinalIgnoreCase)) Add(f, g); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        // (only the logs Health is done with: it would lose the errors of the ones it still counts)
        if (groups.Contains(CacheGroup.ErrorLogs)) foreach (var f in ScriptErrors.OldLogs(docs)) Add(f, CacheGroup.ErrorLogs);
        return list;
    }

    // the newest backup, null when none is kept
    // (a backup marked dropped is gone for the player even when Windows still holds a file in it; it is deleted later)
    public static string? Backup(string docs) => Backups(docs).LastOrDefault();
    static string DroppedMark(string docs) => Path.Combine(BackupRoot(docs), "dropped");

    // the backups kept, oldest first
    static List<string> Backups(string docs) => Directory.Exists(BackupRoot(docs)) && !File.Exists(DroppedMark(docs))
        ? Directory.EnumerateDirectories(BackupRoot(docs)).Where(d => !File.Exists(Path.Combine(d, "dropped"))).Order().ToList() : [];

    // moves the caches of those groups into a new dated backup folder; returns the bytes moved. Refuses while the game runs.
    // A move that fails puts back the ones already moved.
    public static long Clean(string docs, IReadOnlyCollection<CacheGroup>? groups = null)
    {
        Engine.CheckWritable();
        return Move(docs, List(docs, groups));
    }

    // only the files chosen one by one; each must still be a cache List gives (never one NeverCleared, never anything else)
    public static long Clean(string docs, IEnumerable<CacheFile> chosen)
    {
        Engine.CheckWritable();
        var wanted = chosen.Select(f => f.Path).ToHashSet(StringComparer.OrdinalIgnoreCase);
        return Move(docs, List(docs, Enum.GetValues<CacheGroup>()).Where(f => wanted.Contains(f.Path)).ToList());
    }

    static long Move(string docs, List<CacheFile> files)
    {
        if (files.Count == 0) return 0;
        // (a dropped backup Windows kept hold of: marked itself, so a new backup beside it does not bring it back)
        var root = BackupRoot(docs);
        if (File.Exists(DroppedMark(docs)))
        {
            Forget(docs);
            if (Directory.Exists(root))
            {
                foreach (var d in Directory.EnumerateDirectories(root)) File.WriteAllText(Path.Combine(d, "dropped"), "");
                Fs.Retry(() => File.Delete(DroppedMark(docs)));
            }
        }
        var to = Path.Combine(root, DateTime.Now.ToString("yyyyMMdd-HHmmss-fff", System.Globalization.CultureInfo.InvariantCulture));
        // (a clock set back, or the hour a change to winter time repeats, can name this copy as an older one: never stale to itself)
        var older = Backups(docs).Where(d => !d.Equals(to, StringComparison.OrdinalIgnoreCase)).ToList();
        Directory.CreateDirectory(to);
        File.WriteAllText(Path.Combine(to, "docs.txt"), docs); // (first: a clean cut off half way can still be restored)
        var moved = new List<(string From, string To)>();
        try
        {
            foreach (var f in files)
            {
                var dest = Path.Combine(to, f.Rel);
                Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                Fs.Retry(() => File.Move(f.Path, dest));
                moved.Add((f.Path, dest));
            }
        }
        catch (Exception first)
        {
            var stays = false;
            foreach (var (from, dest) in Enumerable.Reverse(moved))
                try { Fs.Retry(() => File.Move(dest, from)); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); stays = true; } // (it stays in the backup, which Restore puts back)
            try { if (!Kept(to).Any()) Fs.DeleteClear(to); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
            if (!stays) throw;
            Engine.Log(first);
            throw new SetupException(LeftInCopy);
        }
        // an older backup (its game start never ended well) keeps what this clean did not touch; its copy of the rest is stale
        foreach (var d in older)
            try
            {
                foreach (var f in files)
                    if (Path.Combine(d, f.Rel) is var stale && File.Exists(stale)) File.Delete(stale);
                if (!Kept(d).Any()) Fs.DeleteClear(d);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        return files.Sum(f => f.Size);
    }

    // (a stray .tmp is what an antivirus adds for a moment; the only cache ending so is the unfinished *.dbc.tmp)
    static IEnumerable<string> Kept(string backup) => Directory.EnumerateFiles(backup, "*", SearchOption.AllDirectories)
        .Where(f => Path.GetRelativePath(backup, f) is not ("docs.txt" or "dropped")
            && (!f.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase) || f.EndsWith(".dbc.tmp", StringComparison.OrdinalIgnoreCase)));

    // puts every backup back over whatever the game rebuilt since, the newest one last (last: only that one, to undo the last
    // Clean); false when there is none
    public static bool Restore(string docs, bool last = false)
    {
        Engine.CheckWritable();
        var all = Backups(docs);
        if (last) all = all.TakeLast(1).ToList();
        foreach (var from in all)
        {
            foreach (var f in Kept(from).ToList())
            {
                var dest = Path.Combine(docs, Path.GetRelativePath(from, f));
                Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                Fs.Retry(() => File.Move(f, dest, true));
            }
        }
        // (an emptied backup an antivirus still holds is marked dropped on its own: hidden now, deleted by the next Forget; the
        // older ones Undo did not put back stay)
        foreach (var from in all)
            try { Fs.DeleteClear(from); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                Engine.Log(e);
                try { File.WriteAllText(Path.Combine(from, "dropped"), ""); } catch (Exception e2) when (e2 is IOException or UnauthorizedAccessException) { Engine.Log(e2); }
            }
        return all.Count > 0;
    }

    // drops that game's backups (it started and closed normally since the clean)
    public static void Forget(string docs)
    {
        var root = BackupRoot(docs);
        // what an earlier Forget renamed but could not delete (older versions renamed theirs in the launcher's data)
        foreach (var (dir, pattern) in new[] { (Path.GetDirectoryName(root)!, ApexSetup.Backups.GameCaches + ".old-*"), (Paths.Data, "cache-backup.old-*") })
            foreach (var old in Directory.Exists(dir) ? Directory.EnumerateDirectories(dir, pattern) : [])
                try { Fs.DeleteClear(old); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        if (!Directory.Exists(root)) return;
        // renamed first, so the backup is gone at once even while Windows finishes deleting files an antivirus or indexer
        // still holds (deleting in place could leave the folder half there, or vanishing under the dropped mark)
        var gone = root + ".old-" + DateTime.Now.Ticks;
        try { Fs.Retry(() => Directory.Move(root, gone)); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            // the folder itself held: marked dropped now, deleted by the next Clean or Forget
            Engine.Log(e);
            try { Directory.CreateDirectory(root); File.WriteAllText(DroppedMark(docs), ""); } catch (Exception e2) when (e2 is IOException or UnauthorizedAccessException) { Engine.Log(e2); }
            return;
        }
        try { Fs.DeleteClear(gone); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }
}
