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
    public static readonly List<IModCheck> All = [new MissingAssembly(), new DuplicateAssembly()];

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
    static readonly System.Text.RegularExpressions.Regex Game = new(@"^(mscorlib|System(\..+)?|Mono\..+|ScriptCore|SimIFace|UI|Sims3.*)$",
        System.Text.RegularExpressions.RegexOptions.IgnoreCase);
    // (per package; read again when it changes)
    static readonly Dictionary<string, (long Size, DateTime Time, List<(string Name, string[] Refs)> Asms)> Seen = new(StringComparer.OrdinalIgnoreCase);

    // the script assemblies of the packages that are on, each with what it references
    internal static List<(ModFile Mod, string Name, string[] Refs)> Assemblies(IReadOnlyList<ModFile> mods)
    {
        var found = new List<(ModFile Mod, string Name, string[] Refs)>();
        foreach (var m in mods.Where(m => m.Enabled && m.Path.EndsWith(".package", StringComparison.OrdinalIgnoreCase)))
        {
            List<(string Name, string[] Refs)> asms;
            try
            {
                var fi = new FileInfo(m.Path);
                lock (Seen)
                    if (Seen.TryGetValue(m.Path, out var seen) && seen.Size == fi.Length && seen.Time == fi.LastWriteTimeUtc) asms = seen.Asms;
                    else Seen[m.Path] = (fi.Length, fi.LastWriteTimeUtc, asms = ScriptErrors.ReferencesIn(m.Path));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { continue; }
            found.AddRange(asms.Select(a => (m, a.Name, a.Refs)));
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

// One script assembly in two packages that load: a mod installed twice (the same file or two builds of it, loose or in a
// merge). Only one copy of an assembly name loads, and the mods built against the other build can break or crash the game.
public sealed class DuplicateAssembly : IModCheck
{
    public string Name => "duplicate assembly";
    public const string Text = "{0} is in more than one mod: {1}. The game loads only one of them, which can break script mods or crash the game. Keep one and turn off the others.";

    public IEnumerable<ModFinding> Check(IReadOnlyList<ModFile> mods, Game game, string docs)
    {
        var loaded = ModLibrary.LoadedBy(docs);
        foreach (var asm in MissingAssembly.Assemblies(mods).Where(a => loaded is null || loaded(Path.GetRelativePath("Mods", a.Mod.Rel))).GroupBy(a => a.Name, StringComparer.OrdinalIgnoreCase))
            if (asm.Select(a => a.Mod).Distinct().ToList() is { Count: > 1 } twice)
                yield return new(new(Severity.Warning, Text,
                    [asm.Key, string.Join(", ", twice.Select(m => m.Name))]), twice.Select(m => m.Path).ToList());
    }
}
