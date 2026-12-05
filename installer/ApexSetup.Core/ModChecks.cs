namespace ApexSetup;

// The place for checks that find problems between the player's mods (a mod that breaks another, an outdated script mod).
// A check gets the mod list once and returns findings tied to the files involved: the Mods screen marks those rows
// "Needs a look" and Health lists the findings under Mods. Add a class implementing IModCheck to All.
public interface IModCheck
{
    string Name { get; }
    IEnumerable<ModFinding> Check(IReadOnlyList<ModFile> mods, Game game, string docs);
}

// Finding as Compat writes it (an English key with {0} arguments, an optional fix and link); Files: the mods involved
public sealed record ModFinding(Finding Finding, IReadOnlyList<string> Files);

public static class ModChecks
{
    public static readonly List<IModCheck> All = [new MissingAssembly(), new DuplicateAssembly(), new TinyUiFixStale()];

    // every check, each on its own: one that throws is logged and the others still run
    public static List<ModFinding> Run(IReadOnlyList<ModFile> mods, Game game, string docs)
    {
        var found = new List<ModFinding>();
        foreach (var c in All)
        {
            try { found.AddRange(c.Check(mods, game, docs)); }
            catch (Exception e) { Engine.Log(new InvalidOperationException($"Mod check {c.Name} failed", e)); }
        }
        return found;
    }
}

// A script mod that references an assembly no installed package provides: an add-on without its base mod. EA's
// TuningControl.TuneAssemblies stops at the first assembly whose types do not load, so the script mods after it in load
// order never start (sims3-modernization docs/339).
public sealed class MissingAssembly : IModCheck
{
    public string Name => "missing assembly";

    // the game's and Mono's own assemblies. shortcut: told by name; a mod assembly named like them is never flagged
    internal static readonly System.Text.RegularExpressions.Regex Game = new(@"^(mscorlib|System(\..+)?|Mono\..+|ScriptCore|SimIFace|UI|Sims3.*)$",
        System.Text.RegularExpressions.RegexOptions.IgnoreCase);
    // (per package; read again when it changes)
    static readonly Dictionary<string, (long Size, DateTime Time, List<(string Name, string[] Refs, string Key, string Hash, Guid Mvid)> Asms)> Seen = new(StringComparer.OrdinalIgnoreCase);

    // the script assemblies of the packages that are on, each with what it references, its resource key, its image's hash and its MVID
    internal static List<(ModFile Mod, string Name, string[] Refs, string Key, string Hash, Guid Mvid)> Assemblies(IReadOnlyList<ModFile> mods)
    {
        var found = new List<(ModFile Mod, string Name, string[] Refs, string Key, string Hash, Guid Mvid)>();
        foreach (var m in mods.Where(m => m.Enabled && m.Path.EndsWith(".package", StringComparison.OrdinalIgnoreCase)))
        {
            List<(string Name, string[] Refs, string Key, string Hash, Guid Mvid)> asms;
            try
            {
                var fi = new FileInfo(m.Path);
                lock (Seen)
                    if (Seen.TryGetValue(m.Path, out var seen) && seen.Size == fi.Length && seen.Time == fi.LastWriteTimeUtc) asms = seen.Asms;
                    else Seen[m.Path] = (fi.Length, fi.LastWriteTimeUtc, asms = ScriptErrors.ReferencesIn(m.Path));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { continue; }
            found.AddRange(asms.Select(a => (m, a.Name, a.Refs, a.Key, a.Hash, a.Mvid)));
        }
        return found;
    }

    public IEnumerable<ModFinding> Check(IReadOnlyList<ModFile> mods, Game game, string docs)
    {
        var found = Assemblies(mods);
        var provided = found.Select(a => a.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        // one finding per package: a mod with several assemblies (Seasons Expanded has seven) is named once
        foreach (var mod in found.GroupBy(a => a.Mod))
            if (mod.SelectMany(a => a.Refs).Where(r => !Game.IsMatch(r) && !provided.Contains(r)).Distinct(StringComparer.OrdinalIgnoreCase).ToList() is { Count: > 0 } missing)
                yield return new(new(Severity.Warning, "{0} needs {1}, and no installed mod has it. Until you add it, script mods loaded after {0} may not start.",
                    [mod.Key.Name, string.Join(", ", missing)]), [mod.Key.Path]);
    }
}

// One script assembly in two packages that load with different code: two builds of a mod (loose or in a merge). Only one
// copy of an assembly name loads, and the mods built against the other build can break or crash the game.
public sealed class DuplicateAssembly : IModCheck
{
    public string Name => "duplicate assembly";
    public const string Text = "{0} is in more than one mod with different code: {1}. The game uses only one of them, so an older build may win. Keep the newest and turn off the others.";
    // (a copy the launcher installed is turned off in Components, never here: it is the one kept)
    public const string TextKept = "{0} is in more than one mod with different code: {1}. The game uses only one of them, so an older build may win. Keep {2}, which the launcher installed, and turn off the others.";
    public static bool Is(string text) => text is Text or TextKept;

    // Copies of one assembly name (image hash, S3SA resource key, Resource.cfg priority): do they differ in what loads?
    // Identical images are one copy. All under one key, the game keeps one image per key, the highest priority's: one copy
    // strictly above the others is an override on purpose (Tiny UI Fix's patched NRaas). Else Mono keeps whichever loads first.
    public static bool Differ(IReadOnlyCollection<(string Hash, string Key, int Priority)> copies)
    {
        var builds = copies.GroupBy(c => c.Hash).Select(g => g.Max(c => c.Priority)).ToList();
        return builds.Count > 1 && (copies.Select(c => c.Key).Distinct().Count() > 1 || builds.Count(p => p == builds.Max()) > 1);
    }

    public IEnumerable<ModFinding> Check(IReadOnlyList<ModFile> mods, Game game, string docs)
    {
        var loaded = ModLibrary.LoadedBy(docs);
        var priority = ModLibrary.PriorityOf(docs);
        static string Rel(ModFile m) => Path.GetRelativePath("Mods", m.Rel);
        // (the game's own assemblies, as core mods carry them, are not a mod installed twice)
        foreach (var asm in MissingAssembly.Assemblies(mods).Where(a => !MissingAssembly.Game.IsMatch(a.Name) && (loaded is null || loaded(Rel(a.Mod)))).GroupBy(a => a.Name, StringComparer.OrdinalIgnoreCase))
            if (asm.Select(a => a.Mod).Distinct().ToList() is { Count: > 1 } twice && Differ(asm.Select(a => (a.Hash, a.Key, priority?.Invoke(Rel(a.Mod)) ?? 0)).ToList()))
                yield return new(twice.FirstOrDefault(m => m.Locked) is { } kept
                    ? new(Severity.Warning, TextKept, [asm.Key, string.Join(", ", twice.Select(Rel)), Rel(kept)])
                    : new(Severity.Warning, Text, [asm.Key, string.Join(", ", twice.Select(Rel))]), twice.Select(m => m.Path).ToList());
    }
}

// Tiny UI Fix carries patched copies of other mods' script assemblies under their own S3SA keys at a higher priority, and
// keeps the MVID of the build it patched. A loaded copy it overrides with another MVID is a mod updated since Tiny UI Fix
// last ran: the game still loads the old patched build.
public sealed class TinyUiFixStale : IModCheck
{
    public string Name => "tiny ui fix out of date";
    public const string Text = "Tiny UI Fix was made for an older {0}. Run Tiny UI Fix again so {0} keeps working with the bigger interface.";
    const string Own = "TinyUIFixForTS3";

    public IEnumerable<ModFinding> Check(IReadOnlyList<ModFile> mods, Game game, string docs)
    {
        // (without a Resource.cfg nothing loads, and no copy overrides another)
        if (ModLibrary.LoadedBy(docs) is not { } loaded || ModLibrary.PriorityOf(docs) is not { } priority) yield break;
        static string Rel(ModFile m) => Path.GetRelativePath("Mods", m.Rel);
        var asms = MissingAssembly.Assemblies(mods).Where(a => loaded(Rel(a.Mod))).ToList();
        var tinies = asms.Where(a => a.Name.Equals(Own, StringComparison.OrdinalIgnoreCase)).Select(a => a.Mod).ToHashSet();
        foreach (var tiny in tinies)
        {
            var top = priority(Rel(tiny));
            // the copy the game would load without Tiny UI Fix, or none when another copy outranks the patched one (it never loads)
            ModFile? Replaced(string name, string key, Guid mvid)
            {
                var others = asms.Where(o => o.Mod != tiny && o.Key == key && o.Name.Equals(name, StringComparison.OrdinalIgnoreCase)).ToList();
                if (others.Any(o => priority(Rel(o.Mod)) > top)) return null;
                var under = others.Where(o => !tinies.Contains(o.Mod) && priority(Rel(o.Mod)) < top).OrderByDescending(o => priority(Rel(o.Mod))).ToList();
                return under.Count > 0 && under[0].Mvid != mvid ? under[0].Mod : null;
            }
            var stale = asms.Where(a => a.Mod == tiny && !a.Name.Equals(Own, StringComparison.OrdinalIgnoreCase))
                .Select(p => (p.Name, Updated: Replaced(p.Name, p.Key, p.Mvid))).Where(x => x.Updated is not null).ToList();
            if (stale.Count > 0)
                yield return new(new(Severity.Warning, Text, [string.Join(", ", stale.Select(x => x.Name).Distinct(StringComparer.OrdinalIgnoreCase))]),
                    stale.Select(x => x.Updated!.Path).Prepend(tiny.Path).Distinct(StringComparer.OrdinalIgnoreCase).ToList());
        }
    }
}
