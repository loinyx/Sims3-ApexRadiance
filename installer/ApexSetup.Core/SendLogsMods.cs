using System.Diagnostics;
using System.Text;

namespace ApexSetup;

// "Send logs": the list of the player's mods (names, folders, sizes and script assemblies; never the files) with what
// breaks a game most often first: the same script mod twice (one script assembly in two packages: the game loads both, or
// a stale copy wins), byte-identical copies, one file name in two folders, and packages deeper than Resource.cfg reads.
// Players' reports had ld_MonoPatcher.package in two folders and a store object twice, found only by hand.
public static class SendLogsMods
{
    public const int MaxDepth = 5; // Resource.cfg: Packages/*.package .. Packages/*/*/*/*/*.package

    public sealed record Package(string Path, string Rel, long Size, string? Assembly);

    // every .package under Mods (Packages, Overrides and anything else Resource.cfg may name) and the Disabled folder
    public static List<Package> List(string docs)
    {
        var mods = Path.Combine(docs, "Mods");
        var found = new List<Package>();
        if (!Directory.Exists(mods)) return found;
        IEnumerable<string> files;
        try { files = Directory.EnumerateFiles(mods, "*.package", new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true }).ToList(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return found; }
        foreach (var f in files)
        {
            try
            {
                var size = new FileInfo(f).Length;
                found.Add(new Package(f, Path.GetRelativePath(mods, f), size, ScriptAssembly(f)));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
        return found.OrderBy(p => p.Rel, StringComparer.OrdinalIgnoreCase).ToList();
    }

    // the first S3SA's assembly name, null for a package without scripts (or one that cannot be read)
    static string? ScriptAssembly(string path)
    {
        try
        {
            var e = Dbpf.Index(path).FirstOrDefault(x => x.Type == ModKinds.S3sa);
            return e.Size > 0 && Dbpf.Read(path, e) is { } bytes ? ModKinds.AssemblyName(bytes) ?? "(script, name not readable)" : null;
        }
        catch (Exception e) when (e is not OutOfMemoryException) { return null; } // (a damaged package: whatever its bytes throw)
    }

    // where a package is relative to Mods: in Packages (and how deep), Overrides, the switched-off folder, or elsewhere
    static int PackagesDepth(string rel)
    {
        var parts = rel.Split(Path.DirectorySeparatorChar);
        return parts.Length > 1 && parts[0].Equals("Packages", StringComparison.OrdinalIgnoreCase) ? parts.Length - 1 : -1;
    }

    public static string Text(IReadOnlyList<Package> packages, string bin, string disabledDir)
    {
        var sb = new StringBuilder("Mods (names, folders and sizes only; no mod file is included)\r\n");
        bool Off(Package p) => p.Path.StartsWith(disabledDir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
        var on = packages.Where(p => !Off(p)).ToList();
        var loaded = on.Where(p => PackagesDepth(p.Rel) is >= 1 and <= MaxDepth).ToList();
        sb.AppendLine(FormattableString.Invariant($"{on.Count} packages under Mods ({on.Sum(p => p.Size) >> 20} MB), {on.Count(p => p.Assembly is not null)} with scripts; {packages.Count - on.Count} switched off by Apex Launcher"));
        sb.AppendLine();

        var issues = 0;
        void Section(string title, IEnumerable<IGrouping<string, Package>> groups)
        {
            var list = groups.Where(g => g.Count() > 1).OrderBy(g => g.Key, StringComparer.OrdinalIgnoreCase).ToList();
            if (list.Count == 0) return;
            issues += list.Count;
            sb.AppendLine(title);
            foreach (var g in list)
            {
                sb.AppendLine("  " + g.Key);
                foreach (var p in g) sb.AppendLine(FormattableString.Invariant($"    {p.Rel} ({p.Size / 1024} KB)"));
            }
            sb.AppendLine();
        }
        // (switched-off copies are left out: the game does not read them)
        Section("SAME SCRIPT MOD TWICE (one script assembly in two packages: the game loads both, or an old copy wins):",
            loaded.Where(p => p.Assembly is not null && !ModKinds.GameAssemblies.Contains(p.Assembly)).GroupBy(p => p.Assembly!, StringComparer.OrdinalIgnoreCase));
        Section("SAME FILE TWICE (byte-identical copies):", IdenticalGroups(loaded));
        Section("SAME FILE NAME IN TWO FOLDERS:", loaded.GroupBy(p => Path.GetFileName(p.Rel), StringComparer.OrdinalIgnoreCase));
        var deep = on.Where(p => PackagesDepth(p.Rel) > MaxDepth).ToList();
        if (deep.Count > 0)
        {
            issues++;
            sb.AppendLine($"NOT LOADED, more than {MaxDepth} folders deep in Packages (Resource.cfg reads {MaxDepth}):");
            foreach (var p in deep) sb.AppendLine("  " + p.Rel);
            sb.AppendLine();
        }
        if (issues == 0) sb.AppendLine("No duplicate packages found.\r\n");

        sb.AppendLine("Game\\Bin add-ons:");
        foreach (var f in BinAddOns(bin)) sb.AppendLine("  " + f);
        sb.AppendLine();
        sb.AppendLine("All packages (folder under Mods, size, script assembly):");
        foreach (var p in packages)
            sb.AppendLine(FormattableString.Invariant($"  {p.Rel} ({p.Size / 1024} KB)") + (p.Assembly is { } a ? ", script " + a : "") + (Off(p) ? ", switched off" : ""));
        return sb.ToString();
    }

    // identical bytes: equal size first, then SHA-256 (ModLibrary.Duplicates, its cache and its 512 MB limit)
    static IEnumerable<IGrouping<string, Package>> IdenticalGroups(IReadOnlyList<Package> packages)
    {
        var files = packages.Select(p => new ModFile(p.Path, p.Rel, p.Size, ModKind.Package, true, false)).ToList();
        var pairs = ModLibrary.Duplicates(files);
        if (pairs.Count == 0) return [];
        // (every later copy points at the first, the first at the second: the lower of a path and its pair is the first)
        var rel = packages.ToDictionary(p => p.Path, p => p.Rel, StringComparer.OrdinalIgnoreCase);
        string First(string p) => string.Compare(pairs[p], p, StringComparison.OrdinalIgnoreCase) < 0 ? pairs[p] : p;
        return packages.Where(p => pairs.ContainsKey(p.Path)).GroupBy(p => rel[First(p.Path)], StringComparer.OrdinalIgnoreCase);
    }

    // the .asi and .dll files next to the game, with their size and file version
    static IEnumerable<string> BinAddOns(string bin)
    {
        if (!Directory.Exists(bin)) yield break;
        List<string> files;
        try { files = Directory.EnumerateFiles(bin).Where(f => f.EndsWith(".asi", StringComparison.OrdinalIgnoreCase) || f.EndsWith(".dll", StringComparison.OrdinalIgnoreCase)).OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToList(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { yield break; }
        foreach (var f in files)
        {
            string line;
            try
            {
                var info = new FileInfo(f);
                var v = FileVersionInfo.GetVersionInfo(f).FileVersion;
                line = FormattableString.Invariant($"{info.Name} ({info.Length / 1024} KB, {info.LastWriteTime:yyyy-MM-dd}{(string.IsNullOrWhiteSpace(v) ? "" : ", version " + v.Trim())})");
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { continue; }
            yield return line;
        }
    }

    // the list as a text file in dir, for Send logs to pick up like the other logs; null when it cannot be written
    public static string? Write(string dir, string docs, string bin)
    {
        try
        {
            Directory.CreateDirectory(dir);
            var path = Path.Combine(dir, "mods-inventory.txt");
            File.WriteAllText(path, Text(List(docs), bin, Mods.Disabled(docs)));
            return path;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); return null; }
    }
}
