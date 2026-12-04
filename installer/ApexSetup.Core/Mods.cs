namespace ApexSetup;

public enum ModKind { Package, Script, Cas, Objects, Lighting, Sound, Textures, Tuning, Interface, Asi }

// One mod file as the Mods screen lists it. Rel is its path as the game sees it (under Mods, or under Game\Bin for an
// ASI), the same whether it is on or off. Locked: the launcher installed it (switched in Components) or it is in Game\Bin.
public sealed record ModFile(string Path, string Rel, long Size, ModKind Kind, bool Enabled, bool Locked)
{
    // the file's own type, for the Mods screen's tabs: a package of Mods or an ASI plugin
    public string FileType => Path.EndsWith(".asi", StringComparison.OrdinalIgnoreCase) ? "asi" : "package";
    public string Name => System.IO.Path.GetFileName(Path);
    public string Folder => System.IO.Path.GetDirectoryName(Rel) ?? "";
}

// The player's mods: .package files under Documents\...\Mods and the .asi files in Game\Bin. A mod is switched off by
// moving it to Mods\Disabled (Apex Launcher) (outside Packages, so Resource.cfg does not load it) and on by moving it
// back to the same place. Only the player's Documents is touched: no admin needed.
public static class Mods
{
    public const string DisabledName = "Disabled (Apex Launcher)";
    public static string Disabled(string docs) => Backups.Of(docs, Backups.ModsOff);
    static string OldDisabled(string docs) => Path.Combine(docs, "Mods", DisabledName); // (before 4.2: inside Mods)

    // resource types that say what a package is, read from its index (checked on a player's 80 mods)
    const uint S3sa = 0x073FAA07, Casp = 0x034AEECB, Objd = 0x319E4F1D, Objk = 0x02DC343F, Ftpt = 0xD382BF57, Lite = 0x03B4C61D,
        LightFx = 0x1F886EAD, Img = 0x00B2D882, Png = 0x2F7D0004, Xml = 0x0333406C, Itun = 0x03B33DDF, Layout = 0x025C95B6,
        Stbl = 0x220557DA, PackageManifest = 0x0166038C;
    static readonly uint[] Audio = [0x01A527DB, 0x01EEF63A, 0x8070223D];
    // the thumbnail types of CAS parts and objects, tried in this order: an object's 128, 54 then 32 px one (a 32 px picture
    // stretched over a 148 px tile reads blurred), then the others (unverified beyond a few packages)
    public static readonly uint[] ThumbTypes = [0x0580A2B6, 0x0580A2B5, 0x0580A2B4, 0x0589DC47, 0x0589DC46, 0x0589DC45, 0x0589DC44];

    public static List<ModFile> List(Game g, string docs, bool kinds = true)
    {
        var list = new List<ModFile>();
        var mods = Path.Combine(docs, "Mods");
        var (off, oldOff) = (Disabled(docs), OldDisabled(docs));
        var managed = Manifest.Load(g.Bin).Files.Select(f => Path.IsPathRooted(f.Path) ? f.Path : Path.Combine(g.Bin, f.Path))
            .ToHashSet(StringComparer.OrdinalIgnoreCase);
        // a test kit's files too: one moved, turned off or merged would stay after the kit comes out
        managed.UnionWith(Kits.LoadRecord(g.Bin)?.Files.Select(f => f.Dest) ?? []);
        if (Directory.Exists(mods))
            foreach (var p in Files(mods, "*.package").Where(p => !ModMerge.Keeps(docs, p)))
            {
                // (one an older launcher turned off and that could not move to Backups yet)
                var isOff = p.StartsWith(oldOff + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
                var rel = Path.Combine("Mods", Path.GetRelativePath(isOff ? oldOff : mods, p));
                list.Add(new ModFile(p, rel, Size(p), kinds ? KindOf(p) : ModKind.Package, !isOff, managed.Contains(p)));
            }
        if (Directory.Exists(off))
            foreach (var p in Files(off, "*.package"))
                list.Add(new ModFile(p, Path.Combine("Mods", Path.GetRelativePath(off, p)), Size(p), kinds ? KindOf(p) : ModKind.Package, false, managed.Contains(p)));
        foreach (var p in new[] { g.Bin, Path.Combine(g.Bin, "scripts"), Path.Combine(g.Bin, "plugins") }.Where(Directory.Exists)
                     .SelectMany(d => Directory.EnumerateFiles(d, "*.asi")))
            list.Add(new ModFile(p, Path.GetRelativePath(g.Root, p), Size(p), ModKind.Asi, true, true));
        // the player's packages first, then the game folder's plugins
        return list.OrderBy(m => m.FileType == "asi" ? 1 : 0)
            .ThenBy(m => m.Rel, StringComparer.OrdinalIgnoreCase).ToList();
    }

    internal static IEnumerable<string> Files(string dir, string pattern)
    {
        // (hidden and system files too: the game loads them)
        try { return Directory.EnumerateFiles(dir, pattern, new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true, AttributesToSkip = 0 }).ToList(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return []; }
    }

    static long Size(string p) { try { return new FileInfo(p).Length; } catch (IOException) { return 0; } }

    // what a mod is, from how many resources of each type it holds: a script first (the rest of it serves the script), then
    // CAS parts and objects, then what most of it is (light, sound, images, tuning, interface layouts)
    public static ModKind KindOf(string package) => KindOf(Dbpf.Index(package).GroupBy(e => e.Type).ToDictionary(x => x.Key, x => x.Count()));

    public static ModKind KindOf(IReadOnlyDictionary<uint, int> n)
    {
        int N(uint t) => n.TryGetValue(t, out var c) ? c : 0;
        if (N(S3sa) > 0) return ModKind.Script;
        if (N(Casp) > 0 && N(Casp) >= N(Objd)) return ModKind.Cas;
        if (N(Objd) + N(Objk) + N(Ftpt) > 0) return ModKind.Objects;
        var total = n.Where(x => x.Key is not (Stbl or PackageManifest)).Sum(x => x.Value);
        if (total == 0) return ModKind.Package;
        bool Most(int c) => c * 2 >= total;
        if (Most(N(Lite) + N(LightFx))) return ModKind.Lighting;
        if (Most(Audio.Sum(N))) return ModKind.Sound;
        if (Most(N(Img) + N(Png))) return ModKind.Textures;
        if (Most(N(Layout))) return ModKind.Interface;
        if (N(Xml) + N(Itun) > 0) return ModKind.Tuning;
        return ModKind.Package;
    }

    public static byte[]? Thumbnail(ModFile m) => m.Kind switch
    {
        _ when m.FileType == "asi" => null,
        _ => Dbpf.First(m.Path, ThumbTypes),
    };

    // Off: moved under Mods\Disabled (Apex Launcher) at the same relative place; on: moved back. The new path, or an
    // exception the UI shows (a locked mod, the game running, a dry run). loaded (ModMerge.LoadedPackages): a mod the game
    // already loads from another folder, the same or another version, stays off; one turned on joins the list.
    public static string SetEnabled(ModFile m, bool on, string docs, List<string>? loaded = null)
    {
        if (m.Locked) throw new SetupException("This mod comes with the launcher. Turn it on or off in Components.");
        Engine.CheckWritable(); // (dry run, or the game running: the game holds its packages open)
        if (m.Enabled == on) return m.Path;
        var under = Path.GetRelativePath("Mods", m.Rel);
        // (the same bytes at its own place are no other copy: TurnOn drops this one)
        if (on && loaded is not null && ModMerge.LoadedCopy(loaded.Where(p => !p.Equals(Path.Combine(docs, "Mods", under), StringComparison.OrdinalIgnoreCase)), m.Path, m.Rel) is { } other)
            throw new SetupException("Another version of {0} is already on in {1}. Turn that one off first.", m.Name, Path.GetDirectoryName(Path.GetRelativePath(docs, other.Path)) ?? "Mods");
        if (on && TurnOn(m.Path, Path.Combine(docs, "Mods", under)) is { } to) { loaded?.Add(to); return to; }
        if (on) throw new SetupException("Another version of {0} is already on in {1}. Turn that one off first.", m.Name, Path.GetDirectoryName(m.Rel) ?? "Mods");
        var target = Free(Path.Combine(Disabled(docs), under));
        Directory.CreateDirectory(Path.GetDirectoryName(target)!);
        Fs.Retry(() => File.Move(m.Path, target)); // (an antivirus or OneDrive scan holds a file a moment)
        return target;
    }

    // the launcher log's trail of what the player's own actions move: one line per file (a mod hunt logs one per round), the
    // paths under docs relative to it
    public static Action<string> Trail = _ => { };
    public static void Said(string verb, string? docs, string from, string to)
    {
        if (from.Equals(to, StringComparison.Ordinal)) return;
        string R(string p) => docs is not null && Path.IsPathRooted(p) ? Path.GetRelativePath(docs, p) : p;
        Trail($"mods: {verb} {R(from)} -> {R(to)}");
    }

    // A turned-off mod back at its place, never renamed past a file the player put there since (both would load): the
    // same bytes there and this copy goes; another version there and it stays off (null).
    internal static string? TurnOn(string from, string to)
    {
        if (File.Exists(to))
        {
            if (!Same(from, to)) return null;
            Fs.Delete(from); // (read-only or not)
            return to;
        }
        Directory.CreateDirectory(Path.GetDirectoryName(to)!);
        Fs.Retry(() => File.Move(from, to));
        return to;
    }

    internal static bool Same(string a, string b) => new FileInfo(a).Length == new FileInfo(b).Length && SaveCopies.Sha(a) == SaveCopies.Sha(b);

    // every switched-off mod back in its place (the uninstall leaves no mod hidden in the launcher's folder); one whose place
    // holds another version since, or that the game loads from another folder, stays in Backups, so the uninstall never
    // brings an old build back beside the new one. One held by another program stays off and its error is thrown once every
    // other one is back.
    public static int EnableAll(Game g, string docs)
    {
        var n = 0;
        var loaded = ModMerge.LoadedPackages(docs);
        Exception? held = null;
        foreach (var m in List(g, docs, kinds: false).Where(m => !m.Enabled))
            try
            {
                var to = Path.Combine(docs, m.Rel);
                if (m.FileType == "package" && ModMerge.LoadedCopy(loaded.Where(p => !p.Equals(to, StringComparison.OrdinalIgnoreCase)), m.Path, m.Rel) is { } other)
                    Engine.Log(new InvalidOperationException($"{m.Rel} stays off: {Path.GetRelativePath(docs, other.Path)} is on."));
                else if (TurnOn(m.Path, to) is { } on) { n++; loaded.Add(on); }
                else Engine.Log(new SetupException("{0} stays off: another version is on at its place.", m.Rel));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); held ??= e; }
        try { Fs.DeleteClear(Disabled(docs), () => !Directory.EnumerateFiles(Disabled(docs), "*", SearchOption.AllDirectories).Any()); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        if (held is not null) System.Runtime.ExceptionServices.ExceptionDispatchInfo.Throw(held);
        return n;
    }

    // a file of the same name already there (the player put a copy back by hand): " (2)" before the extension. otherSides: the
    // same folder on the other side, on or off, whose names are taken too (an on and an off mod there would share one Rel),
    // and where a merge keeps its mods of that folder
    public static string Free(string path, params string?[] otherSides)
    {
        bool Taken(string p) => File.Exists(p) || otherSides.Any(o => o is not null && File.Exists(Path.Combine(o, Path.GetFileName(p))));
        if (!Taken(path)) return path;
        var dir = Path.GetDirectoryName(path)!;
        var name = Path.GetFileNameWithoutExtension(path);
        var ext = Path.GetExtension(path);
        for (int i = 2; ; i++)
            if (Path.Combine(dir, $"{name} ({i}){ext}") is var p && !Taken(p)) return p;
    }
}
