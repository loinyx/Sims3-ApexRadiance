using System.IO.Enumeration;

namespace ApexSetup;

public sealed record Save(string Dir, string Name, DateTime LastPlayed);

// The player's saves (Documents\...\Saves\<name>.sims3 folders). "Last played" is the newest file inside, as the restart
// host reads it (a folder's own time misses files rewritten in place); .backup copies do not count.
public static class Saves
{
    // the household photo kept in a save (unverified on saves of every edition: a save without one shows no photo)
    public const uint PhotoType = 0x6B6D837E;

    public static List<Save> List(string docs) => In(Path.Combine(docs, "Saves"));

    // the saves of a folder (Saves, or where the launcher keeps saves out of the game's sight)
    internal static List<Save> In(string dir)
    {
        if (!Directory.Exists(dir)) return [];
        var list = new List<Save>();
        foreach (var d in Directory.EnumerateDirectories(dir, "*.sims3"))
            if (LastWrite(d) is var newest && newest > DateTime.MinValue) list.Add(new Save(d, Path.GetFileNameWithoutExtension(d), newest));
        return list.OrderByDescending(s => s.LastPlayed).ToList();
    }

    // when a save folder's newest file was written; MinValue when it holds none (empty, missing or unreadable)
    internal static DateTime LastWrite(string d)
    {
        var newest = DateTime.MinValue;
        try
        {
            foreach (var f in Directory.EnumerateFiles(d).Where(f => !Passing(f)))
                if (!f.EndsWith(".backup", StringComparison.OrdinalIgnoreCase) && File.GetLastWriteTime(f) is var t && t > newest) newest = t;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        return newest;
    }

    public static Save? Newest(string docs) => List(docs).FirstOrDefault();

    // the save's own household picture (a world file holds one of every household: Meta.data says which)
    public static byte[]? Photo(Save s) => SaveInfo.Photo(s.Dir);

    // what an antivirus puts beside a file it scans and takes away at once (NAME.tmp); no file of a save ends so
    internal static bool Passing(string file) => file.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase);

    // Every file (folders: every folder) under a save's folder, or another of the player's. OneDrive gives its files the mark links have, so the mark alone
    // is no reason to leave one out of a copy: only a folder that is a link is not entered. A folder that can't be listed
    // throws, so no copy counts as whole without it (skip: left out instead).
    public static List<string> Under(string dir, bool folders = false, bool skip = false, int most = int.MaxValue)
    {
        static bool Link(ref FileSystemEntry e) => e.IsDirectory && (e.Attributes & FileAttributes.ReparsePoint) != 0 && LinkTarget(e.ToFullPath()) is not null;
        return new FileSystemEnumerable<string>(dir, (ref FileSystemEntry e) => e.ToSpecifiedFullPath(), new() { RecurseSubdirectories = true, AttributesToSkip = 0, IgnoreInaccessible = skip })
        {
            ShouldIncludePredicate = (ref FileSystemEntry e) => e.IsDirectory == folders && !Link(ref e),
            ShouldRecursePredicate = (ref FileSystemEntry e) => !Link(ref e),
        }.Take(most).ToList();
    }
    public static Func<string, string?> LinkTarget = dir => new DirectoryInfo(dir).LinkTarget; // (settable for tests)

    // the folder the player chose, else the launcher's own in Documents
    public static string BackupDir(string docs) => BackupChoices.Load().FolderOf(docs) ?? OwnBackupDir(docs);
    public static string OwnBackupDir(string docs) => ApexSetup.Backups.Of(docs, ApexSetup.Backups.SaveBackups);

    // a zip of the save folder, checked file by file before it counts (SaveCopies.Zip); the save itself is only read.
    // note: why the launcher made it by itself (SaveCopies.BeforeClean). The uninstall never deletes these.
    public static string Backup(Save s, string docs, string? note = null, CancellationToken ct = default)
    {
        lock (SaveCopies.Gate) return BackupNow(s, docs, note, ct);
    }

    // the day and time in a backup's name, the same in every region (Thai, Arabic and Persian Windows count other years)
    public static string Stamp(DateTime when) => when.ToString("yyyy-MM-dd HH.mm.ss", System.Globalization.CultureInfo.InvariantCulture);

    static string BackupNow(Save s, string docs, string? note, CancellationToken ct)
    {
        var (choices, dir) = (BackupChoices.Load(), BackupDir(docs));
        try { Directory.CreateDirectory(dir); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException && choices.FolderOf(docs) is not null) { Engine.Log(e); throw new SetupException("The backup folder isn't available: {0}", dir); }
        var when = DateTime.Now;
        string zip;
        // (never over an older copy: one made in the same second takes the next)
        while (File.Exists(zip = Path.Combine(dir, $"{s.Name} {Stamp(when)}.zip"))) when = when.AddSeconds(1);
        // (a copy that lets a change go ahead is always compared with the save)
        SaveCopies.Zip(s.Dir, zip, note, choices.Check || note is SaveCopies.BeforeClean or SaveCopies.BeforeRestore || Games.IsRunning(), choices.RememberMods ? SaveBackups.ModsNow(docs) : null, ct,
            companions: SaveCompanions.Files(docs, s.Name));
        return zip;
    }
}
