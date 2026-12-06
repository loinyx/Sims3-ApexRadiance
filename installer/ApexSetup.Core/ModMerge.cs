using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace ApexSetup;

// One English key with {n} arguments, translated by the UI like SetupException
public sealed record MergeReason(string Key, string[] Args)
{
    public string Text => string.Format(Key, Args);
}
public sealed record MergeSkip(ModFile Mod, MergeReason Reason);
// one resource key ("type:group:instance") several packages hold alike: it goes in once
public sealed record MergeDuplicate(string Key, string Kept, IReadOnlyList<string> Dropped);
// mods that change the same game data in different ways (Resources of them), and the loaded ones outside the merge whose
// order against them it would change. They stay out unless the player gives one of them priority.
public sealed record MergeClash(IReadOnlyList<ModFile> Mods, IReadOnlyList<string> Outside, int Resources);
// of the resources a mod in the merge holds differently from another one in it: how many are its own copy, and how many
// another mod's copy replaces (the rest of the mod goes in whole)
public sealed record MergeShare(int Kept, int Replaced);
// whom a mod clashes with: the other mods of the merge (by Rel, in how many resources), those outside it, and its clashing
// resources in all
public sealed record MergeMeets(IReadOnlyDictionary<string, int> With, IReadOnlyList<string> Outside, int Resources);

public sealed class MergePlan
{
    public required string Docs { get; init; }
    public required string Name { get; init; }
    public required string TargetPath { get; init; }   // Mods\<folder>\<name>.package
    public required string TargetRel { get; init; }    // as ModFile.Rel
    public required string StoreDir { get; init; }     // Merged (Apex Launcher)\<name> next to Mods, where the originals go
    public List<ModFile> Inputs { get; } = new();      // in the merge's order (the first one wins a shared key)
    public List<MergeSkip> Skipped { get; } = new();   // (of a merge in parts: on the first part)
    public List<MergeDuplicate> Duplicates { get; } = new();
    public List<MergeClash> Clashes { get; } = new();  // (of a merge in parts: on the first part)
    // The player's order, as Rels, the first one's copy kept. A mod that clashes goes in only when it is listed here; the
    // mods that clash with nothing follow the listed ones in the game's load order.
    public IReadOnlyList<string> Order { get; init; } = [];
    public IReadOnlyList<string> Priority => Order;    // (the name the plan dialog reads)
    public Dictionary<string, MergeShare> Shares { get; } = new(StringComparer.OrdinalIgnoreCase); // by Rel, the mods that clash and go in
    public Dictionary<string, MergeMeets> Meets { get; } = new(StringComparer.OrdinalIgnoreCase); // by Rel, every mod that clashes, in or out (of a merge in parts: on the first part)
    // the script mods set aside: they can be merged on their own, as a second merge
    public IEnumerable<ModFile> Scripts => Skipped.Where(s => s.Reason.Key == ModMerge.ScriptReason).Select(s => s.Mod);
    public List<MergeReason> Refusals { get; } = new();
    public int Resources { get; internal set; }
    public long OutputBytes { get; internal set; }      // exact: header, stored resource bytes, index
    public bool CanRun => Refusals.Count == 0;
    public string? LogPath { get; internal set; }      // set by Run, also when it fails
    internal List<MergeSource> Sources { get; } = new();
    internal long Data => Sources.Sum(s => s.Keep.Sum(e => (long)e.FileSize)) + Made.Sum(m => (long)m.Data.Length);
    internal List<(ModConflicts.Entry E, byte[] Data)> Made { get; } = new(); // written by the merge itself: joined name maps
    internal EditOf? Of { get; init; }                  // the merge this plan changes, when it is not a new one
}

internal sealed record MergeSource(ModFile Mod, long Size, DateTime Written, List<ModConflicts.Entry> Keep);
// A plan for a merge that exists: its file and record, and the files it takes as they are (its own kept originals and files
// from outside Mods, which are no mods of the list)
internal sealed record EditOf(MergeRecord Rec, ModFile Merged, HashSet<string> Held);

public enum MergeStep { Check, Write, Verify, Move, Finish }
// Done / Total: bytes in Check, Write and Verify, files in Move
public readonly record struct MergeProgress(MergeStep Step, long Done, long Total);
public sealed record MergeResult(ModFile Merged, string StoreDir, int Mods, int Resources, long Bytes, string Sha256, string LogPath, TimeSpan Elapsed);

// merge.json, next to the originals
public sealed class MergeOriginal
{
    public string Rel { get; set; } = "";
    public long Size { get; set; }
    public string Sha256 { get; set; } = "";
    public ModNote? Note { get; set; }
    public string? Stored { get; set; }                 // its file name in the merge's folder (null: an older merge, kept under its place in Mods)
}
public sealed class MergeRecord
{
    public int Version { get; set; } = 1;              // 2: no mod that would lose a part went in
    public string Name { get; set; } = "";
    public string Merged { get; set; } = "";           // the merged file's Rel
    public string Sha256 { get; set; } = "";
    public long Size { get; set; }
    public int Resources { get; set; }
    public DateTime Created { get; set; }
    public List<MergeOriginal> Originals { get; set; } = new(); // in the merge's order (the first one wins a shared key)
    public List<string> Priority { get; set; } = new(); // the player's choice between mods that clash (MergePlan.Order)
    public MergePending? Pending { get; set; }          // a change being made (ModMergeTakeOut): undone when found at the next start
    [System.Text.Json.Serialization.JsonIgnore] public string Dir { get; set; } = "";
}
// Paths relative to Documents\...\The Sims 3. Copy: To is a copy the change made (undone by removing it).
public sealed record MergeMove(string From, string To, bool Copy = false);
public sealed class MergePending
{
    public List<MergeMove> Moves { get; set; } = new();
    public string? Tmp { get; set; }                    // the new merged file while it is not in place
    public bool Split { get; set; }                     // a split: once the merged file is gone, it is made
}

// Merge packages into one: the plan says what goes in (mods that change the same game data in different ways stay out, see
// ModMergeSafe), Run writes a temporary file copying every resource's stored bytes as they are (compressed stays
// compressed), reads it back and compares each resource, then moves the originals to Merged (Apex Launcher)\<name>
// (next to Mods, so no Resource.cfg loads them) and renames the new file into place. Split puts the
// originals back by hash and sends the merged file to the Recycle Bin.
// The uninstall leaves merges alone: the merged package works without the launcher, merge.json keeps the notes once the
// launcher's data is gone, and splitting there could stop halfway on a replaced original.
public static partial class ModMerge
{
    public const string FolderName = "Merged (Apex Launcher)";
    public static string Folder(string docs) => Backups.Of(docs, Backups.Merges);
    static string DocsFolder(string docs) => Path.Combine(docs, FolderName); // (2.2 to 4.1: next to Mods)

    // the name offered for a new merge in a folder of Mods: this one, or it with the first number no file or merge there has
    public static string FreeName(string docs, string folderRel, string name)
    {
        bool Taken(string n) => File.Exists(Path.Combine(docs, "Mods", folderRel, n + ".package")) || File.Exists(Path.Combine(Mods.Disabled(docs), folderRel, n + ".package"))
            || Directory.Exists(Path.Combine(Folder(docs), n));
        if (!Taken(name)) return name;
        for (var i = 2; ; i++) if (!Taken($"{name} {i}")) return $"{name} {i}";
    }
    static string OldFolder(string docs) => Path.Combine(docs, "Mods", FolderName); // (where 2.1 and older kept them)
    // an original kept by a merge, not one of the player's mods now
    public static bool Keeps(string docs, string path) => Places(docs)
        .Any(d => Path.GetFullPath(path).StartsWith(Path.GetFullPath(d) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase));
    public const long MaxBytes = int.MaxValue; // (the game is 32-bit and the index offsets are 32-bit)
    const int MaxEntries = 200_000;

    // test hook: called at "write" (after the first resource), "verify", "move" (after each original) and "rename"; in a
    // change to a merge at "journal" (the moves written down), "edit" (after each move) and "commit"
    public static Action<string> FailPoint = _ => { };
    // test hook: the Recycle Bin (tests must not fill the real one)
    public static Action<string> Recycle = ModLibrary.Recycle;

    static MergeReason R(string key, params string[] args) => new(key, args);
    static string Slash(string p) => p.Replace('\\', '/');
    static string UnderMods(string rel) => Path.GetRelativePath("Mods", rel);
    public static string KeptPath(MergeRecord r, MergeOriginal o) => Path.Combine(r.Dir, o.Stored ?? UnderMods(o.Rel));
    // a free file name in a merge's folder: the original's own, else "name (2).package" (one name from two folders)
    static string StoreName(string dir, string rel, ISet<string> used)
    {
        var (stem, ext) = (Path.GetFileNameWithoutExtension(rel), Path.GetExtension(rel));
        var n = stem + ext;
        for (var i = 2; used.Contains(n) || File.Exists(Path.Combine(dir, n)) || Directory.Exists(Path.Combine(dir, n)); i++) n = $"{stem} ({i}){ext}";
        used.Add(n);
        return n;
    }

    public const string ClashReason = "Changes the same game data as {0}. A merge keeps only one version.";
    public const string ScriptReason = "A script mod: left out unless you include scripts.";
    public const string LeftOutReason = "You left it out.";
    public const long PartBytes = 1L << 30; // (the size asked of one part of a merge in parts: the game is a 32-bit program)

    // ---------- plan ----------
    // order: the player's order, as Rels, the first one's copy kept where two mods hold a resource differently. A mod that
    // clashes goes in only when it is in the order, so one the player has not decided on stays out. leaveOut: the mods the
    // player leaves out (they stay in the plan, skipped, so the choice can be shown and taken back).
    public static MergePlan Plan(string docs, IReadOnlyList<ModFile> mods, string name, string folderRel, bool includeScripts, IReadOnlyList<string>? order = null, IReadOnlyCollection<string>? leaveOut = null)
        => Plans(docs, mods, name, folderRel, includeScripts, order, leaveOut, long.MaxValue, null)[0];

    // The same merge as several packages of about partBytes at most, "Name 1", "Name 2": each one a merge of its own, to
    // run, split and edit on its own. Mods that clash share a part, so whose copy counts does not depend on the order the
    // game loads the parts in. One plan, under the plain name, when everything fits in one part.
    public static List<MergePlan> PlanParts(string docs, IReadOnlyList<ModFile> mods, string name, string folderRel, bool includeScripts, IReadOnlyList<string>? order = null, IReadOnlyCollection<string>? leaveOut = null, long partBytes = PartBytes)
        => Plans(docs, mods, name, folderRel, includeScripts, order, leaveOut, partBytes, null);

    static List<MergePlan> Plans(string docs, IReadOnlyList<ModFile> mods, string name, string folderRel, bool includeScripts, IReadOnlyList<string>? order, IReadOnlyCollection<string>? leaveOut, long partBytes, EditOf? of)
    {
        order ??= [];
        var leftSet = leaveOut?.ToHashSet(StringComparer.OrdinalIgnoreCase) ?? [];
        var modsDir = Path.GetFullPath(Path.Combine(docs, "Mods"));
        if (name.EndsWith(".package", StringComparison.OrdinalIgnoreCase)) name = name[..^8];
        var common = new List<MergeReason>();
        var folderFull = Path.GetFullPath(Path.Combine(modsDir, folderRel));
        bool Inside(string full, string dir) => full.StartsWith(dir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) || full.Equals(dir, StringComparison.OrdinalIgnoreCase);
        if (!Inside(folderFull, modsDir) || Inside(folderFull, Path.GetFullPath(Mods.Disabled(docs))) || Inside(folderFull, Path.GetFullPath(OldFolder(docs))))
        {
            common.Add(R("That folder is outside Mods."));
            folderFull = modsDir;
        }
        try { ModProfiles.CheckCanSwitch(); } // (and no hunt: it keeps mods by their places)
        catch (SetupException e) { common.Add(new(e.Key, e.Args)); }
        catch (InvalidOperationException e) { common.Add(R(e.Message)); } // (dry run)
        var cfg = Path.Combine(modsDir, "Resource.cfg");
        var dirs = File.Exists(cfg) ? ModConflicts.ParseResourceCfg(File.ReadAllText(cfg)) : null;
        var skipped = new List<MergeSkip>();
        var clashes = new List<MergeClash>();
        var meets = new Dictionary<string, MergeMeets>(StringComparer.OrdinalIgnoreCase);
        var clashKeys = new Dictionary<string, HashSet<(uint, uint, ulong)>>(StringComparer.OrdinalIgnoreCase); // (by Rel)
        var groupOf = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

        // one package of the merge: the name and place checked, then what each mod puts in it
        MergePlan Make(string n, List<(MergeSource Src, (int, int, string) Key)> part)
        {
            var refusals = new List<MergeReason>();
            try { n = ModLibrary.CleanName(n); }
            catch (SetupException e) { refusals.Add(new(e.Key, e.Args)); }
            // (a merge that is off is written where it is, under the folder for switched-off mods)
            var targetPath = Path.Combine(of is null ? folderFull : Path.GetDirectoryName(of.Merged.Path)!, n + ".package");
            var targetRel = Path.Combine("Mods", Path.GetRelativePath(modsDir, Path.Combine(folderFull, n + ".package")));
            var plan = new MergePlan { Docs = docs, Name = n, TargetPath = targetPath, TargetRel = targetRel, StoreDir = of?.Rec.Dir ?? Path.Combine(Folder(docs), n), Order = order, Of = of };
            plan.Refusals.AddRange(refusals);
            plan.Refusals.AddRange(common);
            var (on, off) = (Path.Combine(docs, targetRel), Path.Combine(Mods.Disabled(docs), UnderMods(targetRel)));
            // (a store left holding only merge.json is what an earlier split could not delete: cleaned first, it holds no original)
            if (of is null && !File.Exists(on)) DeleteStore(plan.StoreDir);
            if (of is null ? File.Exists(on) || File.Exists(off) || Directory.Exists(plan.StoreDir) : !targetRel.Equals(of.Merged.Rel, StringComparison.OrdinalIgnoreCase) && (File.Exists(on) || File.Exists(off)))
                plan.Refusals.Add(R("A file or merge named {0} already exists here.", n));
            if (targetPath.Length >= ModLibrary.MaxGamePath) plan.Refusals.Add(R("That name is too long for the game to read. Use a shorter one."));
            if (dirs is null) { plan.Refusals.Add(R("There is no Resource.cfg in Mods, so the game loads no packages from there.")); return plan; }
            if (ModConflicts.LoadKey(dirs, Slash(UnderMods(targetRel))) is null)
                plan.Refusals.Add(R("The game does not load packages from {0} (Resource.cfg).", Path.GetDirectoryName(targetRel) ?? "Mods"));
            if (part.Count < 2) plan.Refusals.Add(R("Select at least two packages that can be merged."));

            // a resource several packages hold alike goes in once; a package's own repeats of one stay
            var owner = new Dictionary<(uint, uint, ulong), int>();
            var dropped = new Dictionary<(uint, uint, ulong), List<string>>();
            var names = new Dictionary<(uint, uint, ulong), List<(int I, ModConflicts.Entry E)>>();
            for (var i = 0; i < part.Count; i++)
            {
                var (src, _) = part[i];
                var all = src.Keep.ToList();
                src.Keep.Clear();
                foreach (var e in all)
                {
                    var k = (e.Type, e.Group, e.Instance);
                    if (e.Type == NameMap) (names.TryGetValue(k, out var m) ? m : names[k] = new()).Add((i, e));
                    if (owner.TryAdd(k, i) || owner[k] == i) { src.Keep.Add(e); continue; }
                    if (!dropped.TryGetValue(k, out var l)) dropped[k] = l = new();
                    if (!l.Contains(src.Mod.Rel)) l.Add(src.Mod.Rel);
                }
                plan.Inputs.Add(src.Mod);
                plan.Sources.Add(src);
            }
            foreach (var (k, l) in dropped)
                plan.Duplicates.Add(new($"{k.Item1:x8}:{k.Item2:x8}:{k.Item3:x16}", part[owner[k]].Src.Mod.Rel, l));
            for (var i = 0; i < part.Count; i++)
                if (clashKeys.TryGetValue(part[i].Src.Mod.Rel, out var mine))
                    plan.Shares[part[i].Src.Mod.Rel] = new(mine.Count(k => owner.GetValueOrDefault(k, -1) == i && dropped.ContainsKey(k)), mine.Count(k => owner.TryGetValue(k, out var o) && o != i));
            foreach (var (k, l) in names.Where(x => x.Value.Any(y => y.I != x.Value[0].I)))
                if (JoinNames(l.Select(x => (part[x.I].Src.Mod.Path, x.E))) is { } joined)
                {
                    part[owner[k]].Src.Keep.RemoveAll(e => (e.Type, e.Group, e.Instance) == k);
                    plan.Made.Add((new(k.Item1, k.Item2, k.Item3, 0, joined.Length, (uint)joined.Length, 0), joined));
                }
            plan.Resources = plan.Sources.Sum(s => s.Keep.Count) + plan.Made.Count;
            plan.OutputBytes = 96 + plan.Data + 4 + 32L * plan.Resources;
            if (plan.OutputBytes > MaxBytes) plan.Refusals.Add(R("The merged package would be over 2 GB."));
            if (plan.Resources > MaxEntries) plan.Refusals.Add(R("The merged package would hold too many resources."));
            return plan;
        }
        if (dirs is null) return [Make(name, [])];

        var ok = new List<(MergeSource Src, (int, int, string) Key)>();
        Warm(mods.Where(m => m.FileType == "package").Select(m => m.Path));
        // (a copy of a mod another merge keeps, merged too, would load twice with nothing left loose to say so)
        var keptElsewhere = Records(docs).Where(r => of is null || !r.Dir.Equals(of.Rec.Dir, StringComparison.OrdinalIgnoreCase))
            .SelectMany(r => r.Originals.Select(o => (O: o, Merge: Path.GetFileNameWithoutExtension(r.Merged)))).ToList();
        // (two builds of one script assembly in one package both load: the first input with it goes in)
        var assemblies = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var m in mods)
        {
            MergeReason? why = null;
            List<ModConflicts.Entry>? entries = null;
            var held = of?.Held.Contains(m.Path) == true;
            var key = ModConflicts.LoadKey(dirs, Slash(UnderMods(m.Rel)));
            if (m.FileType != "package" || !m.Rel.StartsWith("Mods" + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) why = R("Not a package in Mods.");
            else if (m.Locked) why = R("Part of what the launcher installs.");
            else if (!held && !m.Enabled) why = R("Turned off.");
            else if (!held && Keeps(docs, m.Path)) why = R("Kept by an earlier merge.");
            else if (m.Name.StartsWith('~') || m.Name.Contains(".tmp", StringComparison.OrdinalIgnoreCase)) why = R("A temporary file.");
            else if (key is null) why = R("The game does not load it (Resource.cfg).");
            else
            {
                (entries, why) = Probe(m.Path);
                if (entries is not null && !includeScripts && entries.Any(e => e.Type == ModConflicts.TypeS3sa)) why = R(ScriptReason);
            }
            if (why is null && !held && new FileInfo(m.Path).Length is var len && keptElsewhere.FirstOrDefault(k => k.O.Size == len && k.O.Sha256 == Sha(m.Path)).Merge is { } inside)
                why = R("A copy is also inside {0}.", inside);
            if (why is null && entries!.Any(e => e.Type == ModConflicts.TypeS3sa))
            {
                var asms = ScriptErrors.ReferencesIn(m.Path).Select(a => a.Name).ToList();
                if (asms.FirstOrDefault(assemblies.ContainsKey) is { } a) why = R(ClashReason, assemblies[a]);
                else foreach (var x in asms) assemblies[x] = Path.GetFileNameWithoutExtension(m.Name);
            }
            if (why is not null) { skipped.Add(new(m, why)); continue; }
            if (!seen.Add(Path.GetFullPath(m.Path))) continue; // (one file listed twice, or under a name in other case, goes in once)
            var fi = new FileInfo(m.Path);
            ok.Add((new MergeSource(m, fi.Length, fi.LastWriteTimeUtc, entries!), key!.Value));
        }
        ok.Sort((a, b) => ModConflicts.CompareKey(a.Key, b.Key));

        // (mods that clash stay out, unless the player's order says whose copy to keep: the first one's)
        {
            var ranks = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
            for (var i = 0; i < order.Count; i++) ranks.TryAdd(order[i], i);
            int Rank(int i) => ranks.GetValueOrDefault(ok[i].Src.Mod.Rel, -1);
            bool Out(int i) => leftSet.Contains(ok[i].Src.Mod.Rel);
            var left = new HashSet<int>();
            // (against the first part's name: shortcut: a loaded package named between two parts of one merge is judged by the first part's place, upgrade if parts ever clash with one)
            if (ModConflicts.LoadKey(dirs, Slash(UnderMods(Path.Combine("Mods", Path.GetRelativePath(modsDir, Path.Combine(folderFull, name + ".package")))))) is { } tk)
                foreach (var (group, outside, count, keys, pairs, outsideOf) in Clashes(docs, modsDir, dirs, tk, ok, of?.Merged.Path))
                {
                    clashes.Add(new(group.Select(i => ok[i].Src.Mod).ToList(), outside.ToList(), count));
                    foreach (var i in group)
                    {
                        groupOf[ok[i].Src.Mod.Rel] = clashes.Count;
                        clashKeys[ok[i].Src.Mod.Rel] = keys[i];
                        meets[ok[i].Src.Mod.Rel] = new((pairs.GetValueOrDefault(i) ?? []).GroupBy(p => ok[p.Key].Src.Mod.Rel, p => p.Value, StringComparer.OrdinalIgnoreCase).ToDictionary(g => g.Key, g => g.Max(), StringComparer.OrdinalIgnoreCase), outsideOf.GetValueOrDefault(i)?.ToList() ?? [], keys[i].Count);
                        if (Rank(i) >= 0 && !Out(i)) continue;
                        left.Add(i);
                        var with = group.Where(x => x != i).Select(x => Path.GetFileNameWithoutExtension(ok[x].Src.Mod.Name)).Concat(outside).Take(3);
                        skipped.Add(new(ok[i].Src.Mod, Out(i) ? R(LeftOutReason) : R(ClashReason, string.Join(", ", with))));
                    }
                }
            for (var i = 0; i < ok.Count; i++)
                if (Out(i) && left.Add(i)) skipped.Add(new(ok[i].Src.Mod, R(LeftOutReason)));
            ok = ok.Select((o, i) => (o, i)).Where(x => !left.Contains(x.i)).OrderBy(x => Rank(x.i) is var r and >= 0 ? r : int.MaxValue).Select(x => x.o).ToList();
        }

        // in parts: the mods in their order, those of one clash together, a new part where the next ones would not fit
        var parts = new List<List<(MergeSource Src, (int, int, string) Key)>> { ok };
        if (ok.Sum(o => o.Src.Size) > partBytes)
        {
            parts.Clear();
            long size = 0;
            foreach (var unit in ok.GroupBy(o => groupOf.TryGetValue(o.Src.Mod.Rel, out var g) ? g.ToString() : o.Src.Mod.Rel, StringComparer.OrdinalIgnoreCase))
            {
                var bytes = unit.Sum(o => o.Src.Size);
                if (parts.Count == 0 || size + bytes > partBytes) { parts.Add(new()); size = 0; }
                parts[^1].AddRange(unit);
                size += bytes;
            }
            // (a mod alone in a part is no merge: it stays the plain mod it is)
            foreach (var alone in parts.Where(p => p.Count == 1).ToList())
            {
                skipped.Add(new(alone[0].Src.Mod, R("Too big to share a package with others, so it stays as it is.")));
                parts.Remove(alone);
            }
            if (parts.Count == 0) parts.Add(new());
        }
        var plans = parts.Select((p, i) => Make(parts.Count == 1 ? name : $"{name} {i + 1}", p)).ToList();
        plans[0].Skipped.AddRange(skipped);
        plans[0].Clashes.AddRange(clashes);
        foreach (var (rel, m) in meets) plans[0].Meets[rel] = m;
        return plans;
    }

    // A package's index, or why it can't be read, kept while its file stays as it is: a merge of thousands of mods is planned
    // again at each choice, and only what changed is read again.
    static readonly ConcurrentDictionary<string, (long Size, long Written, List<ModConflicts.Entry> Entries)> _probes = new(StringComparer.OrdinalIgnoreCase);

    static (List<ModConflicts.Entry>?, MergeReason?) Probe(string path)
    {
        long size = -1, written = 0;
        try
        {
            var fi = new FileInfo(path);
            if (fi.Exists) (size, written) = (fi.Length, fi.LastWriteTimeUtc.Ticks);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException) { }
        if (size >= 0 && _probes.TryGetValue(path, out var k) && k.Size == size && k.Written == written) return (k.Entries.ToList(), null);
        var (entries, why) = ProbeNow(path);
        if (_probes.Count > 20_000) _probes.Clear();
        if (size >= 0 && entries is not null) _probes[path] = (size, written, entries.ToList()); // (one that can't be read is tried again the next time)
        return (entries, why);
    }

    // the files' indexes read ahead, several at a time (most of a first plan is waiting for files to open)
    static void Warm(IEnumerable<string> paths)
    {
        var left = new ConcurrentQueue<string>(paths);
        Task.WaitAll(Enumerable.Range(0, 6).Select(_ => Task.Run(() => { while (left.TryDequeue(out var p)) Probe(p); })).ToArray());
    }

    // a package's index, checked against the file before anything trusts it (untrusted input), or why not
    static (List<ModConflicts.Entry>?, MergeReason?) ProbeNow(string path)
    {
        try
        {
            long len;
            var head = new byte[96];
            using (var fs = File.OpenRead(path))
            {
                len = fs.Length;
                if (len < 96) return (null, R("Can't read this package: {0}", "too short"));
                fs.ReadExactly(head);
            }
            var magic = Encoding.Latin1.GetString(head, 0, 4);
            if (magic == "DBPP") return (null, R("A protected package: its contents can't be copied."));
            if (magic != "DBPF" || U32(head, 4) != 2) return (null, R("Can't read this package: {0}", "not DBPF 2"));
            if (len > MaxBytes) return (null, R("Can't read this package: {0}", "over 2 GB"));
            uint count = U32(head, 36), size = U32(head, 44), at = U32(head, 64);
            if (count > MaxEntries) return (null, R("Can't read this package: {0}", "index count too large"));
            if (at < 96 || (long)at + size > len || (count > 0 && size < 4 + 20L * count)) return (null, R("Can't read this package: {0}", "index outside the file"));
            var entries = ModConflicts.Package.Open(path).Entries;
            if (entries.Count != count) return (null, R("Can't read this package: {0}", "index count"));
            if (entries.Any(e => e.FileSize < 0 || (long)e.Offset + e.FileSize > len)) return (null, R("Can't read this package: {0}", "a resource points past the end"));
            return (entries, null);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException or IndexOutOfRangeException or OverflowException)
        {
            return (null, R("Can't read this package: {0}", e.Message));
        }
    }
    static uint U32(byte[] b, int p) => BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(p));

    // ---------- run ----------
    public static MergeResult Run(MergePlan plan, IProgress<MergeProgress>? progress, CancellationToken ct)
    {
        if (!plan.CanRun) throw new SetupException("Can't merge: {0}", plan.Refusals[0].Text);
        if (plan.Of is not null) throw new InvalidOperationException("the plan of a change to a merge runs as that change");
        lock (Gate) return RunNow(plan, Paced.Of(progress), ct);
    }

    static MergeResult RunNow(MergePlan plan, IProgress<MergeProgress>? progress, CancellationToken ct)
    {
        var sw = Stopwatch.StartNew();
        using var log = OpenLog("merge", out var logPath);
        plan.LogPath = logPath;
        log.WriteLine($"merge \"{plan.Name}\" -> {plan.TargetRel}: {plan.Inputs.Count} packages, {plan.Resources} resources, {plan.OutputBytes} bytes");
        foreach (var s in plan.Sources) log.WriteLine($"in   {s.Mod.Rel}: {s.Keep.Count} resources kept, {s.Size} bytes");
        foreach (var s in plan.Skipped) log.WriteLine($"skip {s.Mod.Rel}: {s.Reason.Text}");
        foreach (var d in plan.Duplicates) log.WriteLine($"key  {d.Key}: kept from {d.Kept}, dropped from {string.Join(", ", d.Dropped)}");
        foreach (var m in plan.Made) log.WriteLine($"name {m.E.Type:x8}:{m.E.Group:x8}:{m.E.Instance:x16}: the packages' name lists joined");
        var tmp = Path.Combine(Path.GetDirectoryName(plan.TargetPath)!, $"{plan.Name}.package.tmp-{Guid.NewGuid():N}");
        var moves = new List<(string From, string To)>();
        var json = Path.Combine(plan.StoreDir, "merge.json");
        var placed = false;
        try
        {
            // 1. the inputs are as planned (each one's hash, for merge.json, is taken as it is read in 2)
            log.WriteLine("step check");
            log.Flush();
            Engine.CheckWritable();
            var total = plan.Sources.Sum(s => s.Size);
            long done = 0;
            foreach (var s in plan.Sources)
            {
                ct.ThrowIfCancellationRequested();
                Unchanged(s);
                progress?.Report(new(MergeStep.Check, done += s.Size, total));
            }

            // 2. the new file, next to the target
            log.WriteLine("step write " + Path.GetFileName(tmp));
            ct.ThrowIfCancellationRequested();
            log.Flush();
            var (written, sha, hashes) = Write(plan, tmp, progress, ct);

            // 3. read back: the index, and every byte by its hash
            log.WriteLine("step verify");
            log.Flush();
            ct.ThrowIfCancellationRequested();
            FailPoint("verify");
            Verify(tmp, written, sha, progress, ct);
            log.WriteLine($"verified {written.Count} resources, sha256 {sha}");
            ct.ThrowIfCancellationRequested();
            Engine.CheckWritable();
            foreach (var s in plan.Sources) Unchanged(s);

            // 4. the originals into the merge folder (no cancel from here: a rollback instead)
            log.WriteLine("step move");
            log.Flush();
            var used = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var record = new MergeRecord
            {
                Version = 2, Priority = plan.Order.ToList(), Name = plan.Name, Merged = plan.TargetRel, Sha256 = sha, Size = new FileInfo(tmp).Length, Resources = written.Count, Created = DateTime.UtcNow,
                Originals = plan.Sources.Select((s, i) => new MergeOriginal { Rel = s.Mod.Rel, Size = s.Size, Sha256 = hashes[i], Note = ModNotes.Get(s.Mod.Rel), Stored = StoreName(plan.StoreDir, s.Mod.Rel, used) }).ToList(),
            };
            Directory.CreateDirectory(plan.StoreDir);
            record.Dir = plan.StoreDir;
            Save(record);
            foreach (var (s, o) in plan.Sources.Zip(record.Originals))
            {
                var to = KeptPath(record, o);
                Fs.Retry(() => File.Move(s.Mod.Path, to));
                moves.Add((s.Mod.Path, to));
                log.WriteLine($"moved {s.Mod.Rel}");
                progress?.Report(new(MergeStep.Move, moves.Count, plan.Sources.Count));
                FailPoint("move");
            }

            // 5. the merged file into place
            FailPoint("rename");
            Fs.Retry(() => File.Move(tmp, plan.TargetPath));
            placed = true;
            log.WriteLine("step finish: in place");
            progress?.Report(new(MergeStep.Finish, 1, 1));

            // the originals' notes now live in merge.json; the merged file carries their tags
            try
            {
                var tags = new List<string>();
                foreach (var s in plan.Sources)
                    if (ModNotes.Take(s.Mod.Rel)?.Tags is { } t) tags.AddRange(t);
                foreach (var t in tags.Distinct(StringComparer.OrdinalIgnoreCase)) ModNotes.SetTag(plan.TargetRel, t, true);
            }
            catch (Exception e) { log.WriteLine("notes not moved: " + e.Message); Engine.Log(e); } // (the merge is done whatever becomes of them)
            Inner(plan.Docs, record.Originals);
            Forget(plan.Docs);
            var merged = new ModFile(plan.TargetPath, plan.TargetRel, record.Size, Mods.KindOf(plan.TargetPath), true, false);
            log.WriteLine($"done in {sw.ElapsedMilliseconds} ms");
            return new(merged, plan.StoreDir, plan.Sources.Count, written.Count, record.Size, sha, logPath, sw.Elapsed);
        }
        catch (Exception e) when (!placed)
        {
            log.WriteLine($"failed: {e.GetType().Name}: {e.Message}");
            var stuck = new List<string>();
            for (var i = moves.Count - 1; i >= 0; i--)
                try { var m = moves[i]; Fs.Retry(() => File.Move(m.To, m.From)); log.WriteLine("put back " + moves[i].From); }
                catch (Exception x) when (x is IOException or UnauthorizedAccessException) { stuck.Add(moves[i].To); log.WriteLine($"NOT put back {moves[i].To}: {x.Message}"); }
            try { File.Delete(tmp); } catch (Exception x) when (x is IOException or UnauthorizedAccessException) { log.WriteLine("temp file stays: " + x.Message); }
            if (stuck.Count == 0) DeleteStore(plan.StoreDir);
            Forget(plan.Docs);
            log.WriteLine(stuck.Count == 0 ? "everything as it was" : $"{stuck.Count} files stay in {plan.StoreDir}");
            if (stuck.Count > 0) throw new SetupException("The merge failed and {0} files could not be put back. They are in {1}.", stuck.Count.ToString(), plan.StoreDir);
            throw;
        }
    }

    // a merge that went into another one after its file was changed outside the launcher: its record follows the file, so it
    // is still found there
    static void Inner(string docs, IEnumerable<MergeOriginal> originals)
    {
        foreach (var o in originals)
            foreach (var r in Records(docs).Where(r => r.Merged.Equals(o.Rel, StringComparison.OrdinalIgnoreCase) && r.Sha256 != o.Sha256).ToList())
                try { (r.Sha256, r.Size) = (o.Sha256, o.Size); Save(r); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }

    static void Unchanged(MergeSource s)
    {
        var fi = new FileInfo(s.Mod.Path);
        if (!fi.Exists || fi.Length != s.Size || fi.LastWriteTimeUtc != s.Written)
            throw new SetupException("{0} changed while the merge was being prepared. Start the merge again.", s.Mod.Rel);
    }

    // Reports at most every 60 ms, and where a step starts or ends: one report per resource, a hundred thousand of them,
    // kept the window from doing anything else.
    sealed class Paced(IProgress<MergeProgress> to) : IProgress<MergeProgress>
    {
        MergeStep? _step;
        long _last;
        public static IProgress<MergeProgress>? Of(IProgress<MergeProgress>? p) => p is null or Paced ? p : new Paced(p);
        public void Report(MergeProgress p)
        {
            var now = Environment.TickCount64;
            if (p.Step == _step && p.Done < p.Total && now - _last < 60) return;
            (_step, _last) = (p.Step, now);
            to.Report(p);
        }
    }

    const long WholeBytes = 32 << 20, AheadBytes = 128 << 20;

    // A source's bytes (in a buffer to give back) with their hash; one too big to hold is only hashed, and read again where it
    // is copied. Its index must hold what the plan copies from it: a file put in its place can have its size and its date.
    static (byte[]? Bytes, string Sha) Load(MergeSource s, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        void Check(List<ModConflicts.Entry>? now)
        {
            var have = now?.ToHashSet();
            if (have is null || !s.Keep.All(have.Contains)) throw new SetupException("{0} changed while the merge was being prepared. Start the merge again.", s.Mod.Rel);
        }
        if (s.Size > WholeBytes)
        {
            Check(ProbeNow(s.Mod.Path).Item1);
            return (null, Sha(s.Mod.Path, ct));
        }
        var b = System.Buffers.ArrayPool<byte>.Shared.Rent((int)s.Size);
        try
        {
            using (var f = new FileStream(s.Mod.Path, FileMode.Open, FileAccess.Read, FileShare.Read, 1, FileOptions.SequentialScan))
            {
                if (f.Length != s.Size) throw new SetupException("{0} changed while the merge was being prepared. Start the merge again.", s.Mod.Rel);
                f.ReadExactly(b, 0, (int)s.Size);
            }
            var bytes = b.AsSpan(0, (int)s.Size);
            uint at = U32(b, 64), size = U32(b, 44);
            Check((long)at + size <= s.Size ? ModConflicts.ReadIndex(bytes[..96].ToArray(), bytes.Slice((int)at, (int)size).ToArray()) : null);
            return (b, Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant());
        }
        catch { System.Buffers.ArrayPool<byte>.Shared.Return(b); throw; }
    }

    // The header first (every offset is known from the plan), then each resource's stored bytes, then the index. Each source
    // is read once, whole, the next ones ahead while this one is written. Back: what was written, the file's hash and each
    // source's.
    static (List<ModConflicts.Entry> Written, string Sha, List<string> Sources) Write(MergePlan plan, string tmp, IProgress<MergeProgress>? progress, CancellationToken ct)
    {
        var written = new List<ModConflicts.Entry>(plan.Resources);
        var hashes = new List<string>(plan.Sources.Count);
        var buf = new byte[1 << 18];
        long data = plan.Data, done = 0;
        long all = plan.Sources.Sum(s => s.Size), read = 0; // (what the bar follows: a mod with nothing of its own to write is read too)
        var indexAt = 96 + data;
        var indexSize = 4 + 32 * plan.Resources;
        using var file = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        using (var o = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1 << 20))
        {
            void Put(ReadOnlySpan<byte> b) { o.Write(b); file.AppendData(b); }
            var head = new byte[96];
            "DBPF"u8.CopyTo(head);
            BinaryPrimitives.WriteUInt32LittleEndian(head.AsSpan(4), 2);
            BinaryPrimitives.WriteUInt32LittleEndian(head.AsSpan(36), (uint)plan.Resources);
            BinaryPrimitives.WriteUInt32LittleEndian(head.AsSpan(44), (uint)indexSize);
            BinaryPrimitives.WriteUInt32LittleEndian(head.AsSpan(60), 3);
            BinaryPrimitives.WriteUInt32LittleEndian(head.AsSpan(64), (uint)indexAt);
            Put(head);
            var ahead = new Queue<Task<(byte[]? Bytes, string Sha)>>();
            long held = 0;
            for (int i = 0, next = 0; i < plan.Sources.Count; i++)
            {
                for (; next < plan.Sources.Count && (ahead.Count == 0 || ahead.Count < 6 && held + plan.Sources[next].Size <= AheadBytes); next++)
                {
                    var n = plan.Sources[next];
                    held += n.Size;
                    ahead.Enqueue(Task.Run(() => Load(n, ct), ct));
                }
                var s = plan.Sources[i];
                var (bytes, sha) = ahead.Dequeue().GetAwaiter().GetResult();
                held -= s.Size;
                hashes.Add(sha);
                using var src = bytes is null ? new FileStream(s.Mod.Path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16) : null;
                foreach (var e in s.Keep)
                {
                    ct.ThrowIfCancellationRequested();
                    if (bytes is not null)
                    {
                        if ((long)e.Offset + e.FileSize > s.Size) throw new InvalidDataException($"{s.Mod.Rel} ended inside a resource");
                        Put(bytes.AsSpan((int)e.Offset, e.FileSize));
                    }
                    else
                    {
                        src!.Position = e.Offset;
                        for (var left = e.FileSize; left > 0;)
                        {
                            var n = src.Read(buf, 0, Math.Min(buf.Length, left));
                            if (n == 0) throw new InvalidDataException($"{s.Mod.Rel} ended inside a resource");
                            Put(buf.AsSpan(0, n));
                            left -= n;
                        }
                    }
                    written.Add(e with { Offset = (uint)(96 + done) });
                    done += e.FileSize;
                    read += e.FileSize;
                    progress?.Report(new(MergeStep.Write, read, all + 1)); // (+1: the end is said once the index is in)
                    if (written.Count == 1) FailPoint("write");
                }
                if (bytes is not null) System.Buffers.ArrayPool<byte>.Shared.Return(bytes);
                read += s.Size - s.Keep.Sum(e => (long)e.FileSize);
                progress?.Report(new(MergeStep.Write, read, all + 1));
            }
            foreach (var (e, bytes) in plan.Made)
            {
                Put(bytes);
                written.Add(e with { Offset = (uint)(96 + done) });
                done += bytes.Length;
            }
            var idx = new byte[indexSize];
            for (var i = 0; i < written.Count; i++)
            {
                var e = written[i];
                var p = idx.AsSpan(4 + i * 32);
                BinaryPrimitives.WriteUInt32LittleEndian(p, e.Type);
                BinaryPrimitives.WriteUInt32LittleEndian(p[4..], e.Group);
                BinaryPrimitives.WriteUInt32LittleEndian(p[8..], (uint)(e.Instance >> 32));
                BinaryPrimitives.WriteUInt32LittleEndian(p[12..], (uint)e.Instance);
                BinaryPrimitives.WriteUInt32LittleEndian(p[16..], e.Offset);
                BinaryPrimitives.WriteUInt32LittleEndian(p[20..], (uint)e.FileSize | 0x80000000);
                BinaryPrimitives.WriteUInt32LittleEndian(p[24..], e.MemSize);
                BinaryPrimitives.WriteUInt16LittleEndian(p[28..], e.Compressed);
                BinaryPrimitives.WriteUInt16LittleEndian(p[30..], 1); // (committed: what the game writes)
            }
            Put(idx);
            o.Flush(true);
        }
        progress?.Report(new(MergeStep.Write, all, all));
        return (written, Convert.ToHexString(file.GetHashAndReset()).ToLowerInvariant(), hashes);
    }

    // (the whole file's hash is of the very bytes the resources were written from: one pass says each of them is as it was)
    static void Verify(string tmp, List<ModConflicts.Entry> written, string sha, IProgress<MergeProgress>? progress, CancellationToken ct)
    {
        var (entries, why) = ProbeNow(tmp);
        if (entries is null) throw new InvalidDataException("the merged file does not read back: " + why!.Text);
        if (!entries.SequenceEqual(written)) throw new InvalidDataException("the merged file's index differs from what was written");
        if (Sha(tmp, ct, (done, total) => progress?.Report(new(MergeStep.Verify, done, total))) != sha) throw new InvalidDataException("the merged file differs from what was written");
    }

    static string Sha(string path, CancellationToken ct = default, Action<long, long>? said = null)
    {
        ct.ThrowIfCancellationRequested();
        using var f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1, FileOptions.SequentialScan);
        using var h = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var buf = System.Buffers.ArrayPool<byte>.Shared.Rent(1 << 20);
        try
        {
            long done = 0, total = f.Length;
            for (int n; (n = f.Read(buf, 0, buf.Length)) > 0;)
            {
                ct.ThrowIfCancellationRequested();
                h.AppendData(buf, 0, n);
                said?.Invoke(done += n, total);
            }
        }
        finally { System.Buffers.ArrayPool<byte>.Shared.Return(buf); }
        return Convert.ToHexString(h.GetHashAndReset()).ToLowerInvariant();
    }

    // A merge stopped during the move (the launcher closed or was ended): the merged file is not in place and its temporary
    // file is still next to the target. The originals go back and the record and the temporary file go, as a failed merge
    // leaves it. A merged file the player removed leaves no temporary file: its originals stay kept, as Remove says.
    public static void Recover(string docs)
    {
        try { Engine.CheckWritable(); } catch (InvalidOperationException) { return; } // (a dry run, the game running: next time)
        if (!Monitor.TryEnter(Gate)) return; // (a merge is being made: its files are its own)
        try { RecoverNow(docs); }
        finally { Monitor.Exit(Gate); }
    }

    static void RecoverNow(string docs)
    {
        MoveOut(docs);
        // (a change to a merge that did not finish is undone first: the merge as it was)
        foreach (var r in Records(docs).Where(r => r.Pending is not null).ToList())
            try { Undo(docs, r, null); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or SetupException or ArgumentException) { Engine.Log(e); }
        try
        {
            var busy = Records(docs).Where(r => r.Pending is not null).Select(r => Path.GetFullPath(r.Dir)).ToHashSet(StringComparer.OrdinalIgnoreCase);
            foreach (var d in Stores(docs).Where(d => !busy.Contains(Path.GetFullPath(d))).ToList()) SetAside(docs, d);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        foreach (var r in Records(docs).Where(r => r.Pending is null).ToList())
            try
            {
                var dir = Path.GetDirectoryName(Path.Combine(docs, r.Merged))!;
                if (File.Exists(Path.Combine(docs, r.Merged)) || File.Exists(Path.Combine(Mods.Disabled(docs), UnderMods(r.Merged))) || !Directory.Exists(dir)) continue;
                var tmps = Directory.GetFiles(dir, r.Name + ".package.tmp-*");
                if (tmps.Length == 0) continue;
                var taken = false;
                foreach (var o in r.Originals)
                {
                    string from;
                    try { from = StorePath(r, o); } catch (SetupException) { continue; } // (a record that points outside its folder moves nothing)
                    var to = Path.Combine(docs, o.Rel);
                    if (!File.Exists(from)) continue;
                    if (File.Exists(to)) { taken = true; continue; }
                    Directory.CreateDirectory(Path.GetDirectoryName(to)!);
                    Fs.Retry(() => File.Move(from, to));
                }
                if (taken) continue;
                Fs.Retry(() => File.Delete(Path.Combine(r.Dir, "merge.json")));
                DeleteStore(r.Dir);
                foreach (var t in tmps) Fs.Retry(() => File.Delete(t));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException) { Engine.Log(e); }
        // a write cut short before its record was made leaves a .package.tmp-* with nothing naming it: the game never loads
        // it, so it only takes space (one of a record still waiting stays; so does one younger than this launcher)
        try
        {
            var mods = Path.Combine(docs, "Mods");
            var started = System.Diagnostics.Process.GetCurrentProcess().StartTime;
            // (a merge still waiting for its file keeps its temporary files, and so does a change that could not be undone yet)
            var waiting = Records(docs).Where(r => !Present(docs, r)).SelectMany(r => new[] { Path.Combine(Path.GetDirectoryName(Path.Combine(docs, r.Merged))!, r.Name + ".package.tmp-"), Path.Combine(docs, r.Merged) + ".tmp-" })
                .Concat(Records(docs).Where(r => r.Pending is not null).SelectMany(r => r.Pending!.Moves.SelectMany(m => new[] { m.From, m.To }).Append(r.Pending.Tmp ?? "").Where(x => x.Length > 0).Select(x => PendingFull(docs, x)))).ToList();
            foreach (var dir in new[] { mods, Mods.Disabled(docs) }.Where(Directory.Exists))
                foreach (var t in Directory.EnumerateFiles(dir, "*.package.tmp-*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint }).ToList())
                    if (File.GetLastWriteTime(t) < started && !waiting.Any(w => t.StartsWith(w, StringComparison.OrdinalIgnoreCase)))
                        Fs.Retry(() => File.Delete(t));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        try { Relink(docs); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        Forget(docs);
    }

    // a path a waiting change names: under the game's Documents, or under its folder in Backups ("@backups\...")
    const string InBackups = "@backups";
    static string PendingRel(string docs, string full) =>
        Path.GetFullPath(full).StartsWith(Path.GetFullPath(Backups.Of(docs)) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)
            ? Path.Combine(InBackups, Path.GetRelativePath(Backups.Of(docs), full)) : Path.GetRelativePath(docs, full);
    static string PendingFull(string docs, string rel) =>
        rel.StartsWith(InBackups + Path.DirectorySeparatorChar, StringComparison.Ordinal) ? Path.GetFullPath(Path.Combine(Backups.Of(docs), rel[(InBackups.Length + 1)..]))
            : Path.GetFullPath(Path.Combine(docs, rel));

    // every folder merges are kept in: Backups, then where older launchers kept them
    static string[] Places(string docs) => [Folder(docs), DocsFolder(docs), OldFolder(docs)];

    // the merges an older launcher kept go to Backups, each whole (one with a change still waiting stays until it is undone);
    // one that can't (a file in use) stays and is still read from there
    static void MoveOut(string docs)
    {
        foreach (var old in new[] { DocsFolder(docs), OldFolder(docs) }.Where(Directory.Exists))
            try
            {
                Directory.CreateDirectory(Folder(docs));
                foreach (var d in Directory.GetDirectories(old))
                    try
                    {
                        var to = Path.Combine(Folder(docs), Path.GetFileName(d));
                        var json = Path.Combine(d, "merge.json");
                        if (Directory.Exists(to) || File.Exists(json) && File.ReadAllText(json).Contains("\"Moves\"")) continue;
                        if (Path.GetPathRoot(Path.GetFullPath(d))!.Equals(Path.GetPathRoot(Path.GetFullPath(to)), StringComparison.OrdinalIgnoreCase)) Directory.Move(d, to); // (no waiting: the next start tries again)
                        else CopyAcross(d, to, CopyTmp(docs));
                    }
                    catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
                if (!Directory.EnumerateFileSystemEntries(old).Any()) Fs.Retry(() => Directory.Delete(old));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        Forget(docs);
    }

    static string CopyTmp(string docs) => Folder(docs) + ".copying";

    // A folder to another drive: copied beside the place (outside the folder of merges, so a part of it is never read as
    // one), each file checked, renamed into place, and only then deleted where it was.
    public static void CopyAcross(string from, string to, string tmp)
    {
        if (Directory.Exists(tmp)) Directory.Delete(tmp, true); // (a copy that stopped halfway: the folder is still whole where it was)
        foreach (var f in Directory.EnumerateFiles(from, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = 0 }))
        {
            var there = Path.Combine(tmp, Path.GetRelativePath(from, f));
            Directory.CreateDirectory(Path.GetDirectoryName(there)!);
            File.Copy(f, there);
            if (!Mods.Same(f, there)) throw new IOException($"the copy of {f} does not match it");
        }
        Directory.CreateDirectory(tmp);
        Directory.CreateDirectory(Path.GetDirectoryName(to)!);
        Directory.Move(tmp, to);
        Fs.Retry(() => Directory.Delete(from, true));
    }

    // the merge folder once its originals are gone: merge.json and empty folders only
    static void DeleteStore(string dir)
    {
        try
        {
            if (!Directory.Exists(dir)) return;
            Fs.DeleteClear(dir, () => Files(dir).Count == 0);
            var parent = Path.GetDirectoryName(dir)!;
            if (!Directory.EnumerateFileSystemEntries(parent).Any()) { Fs.Retry(() => Directory.Delete(parent)); Fs.Gone(parent); }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }

    static StreamWriter OpenLog(string kind, out string path)
    {
        var dir = Path.Combine(Paths.Data, "logs");
        Directory.CreateDirectory(dir);
        path = Path.Combine(dir, FormattableString.Invariant($"{kind}-{DateTime.Now:yyyyMMdd-HHmmss-fff}.log"));
        return new StreamWriter(path, append: true); // (flushed at each step: a write for each of thousands of lines would cost more than the moves)
    }

    // ---------- what a merged file is made of ----------
    static readonly Dictionary<string, List<MergeRecord>> _records = new(StringComparer.OrdinalIgnoreCase);
    static void Forget(string docs) { lock (_records) _records.Remove(Path.GetFullPath(docs)); }
    static void Save(MergeRecord r) => Fs.WriteAtomic(Path.Combine(r.Dir, "merge.json"), JsonSerializer.Serialize(r, SetupJson.Default.MergeRecord));

    static List<MergeRecord> Records(string docs)
    {
        docs = Path.GetFullPath(docs);
        lock (_records)
        {
            if (_records.TryGetValue(docs, out var l)) return l;
            l = new();
            var read = true;
            foreach (var folder in Places(docs).Where(Directory.Exists))
                foreach (var d in Directory.EnumerateDirectories(folder))
                    try
                    {
                        var j = Path.Combine(d, "merge.json");
                        if (!File.Exists(j)) continue;
                        var r = JsonSerializer.Deserialize(File.ReadAllText(j), SetupJson.Default.MergeRecord);
                        if (r is null) continue;
                        // (a record is read from a folder anyone can put files in: one that names a place outside Mods, or
                        // that is cut short, is no merge of the launcher's, and what its folder keeps shows as kept mods)
                        var inMods = Path.Combine(docs, "Mods") + Path.DirectorySeparatorChar;
                        if (r.Originals is null || r.Originals.Any(o => o is null) || r.Pending is { } p && (p.Moves is null || p.Moves.Any(m => m is null || string.IsNullOrEmpty(m.From) || string.IsNullOrEmpty(m.To)))
                            || r.Name is { } name && (Path.GetFileName(name) != name || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
                            || r.Originals.Any(o => o.Stored is { } s && (s.Length == 0 || Path.GetFileName(s) != s || s.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || s.Equals("merge.json", StringComparison.OrdinalIgnoreCase)))
                            || r.Originals.Select(o => o.Rel).Append(r.Merged).Any(rel => string.IsNullOrEmpty(rel) || !Path.GetFullPath(Path.Combine(docs, rel)).StartsWith(inMods, StringComparison.OrdinalIgnoreCase)))
                        { Engine.Log(new InvalidDataException("not a merge record: " + j)); continue; }
                        r.Priority ??= new();
                        r.Name ??= "";
                        r.Dir = d;
                        l.Add(r);
                    }
                    catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException or ArgumentException or NotSupportedException) { Engine.Log(e); read &= e is not (IOException or UnauthorizedAccessException); }
            if (read) _records[docs] = l; // (one held a moment by another program is read again the next time)
            return l;
        }
    }

    // Documents\...\The Sims 3 from a mod's path and Rel (on or off)
    public static string? DocsOf(ModFile m)
    {
        var p = Path.GetFullPath(m.Path);
        if (p.EndsWith(Path.DirectorySeparatorChar + m.Rel, StringComparison.OrdinalIgnoreCase)) return p[..^(m.Rel.Length + 1)];
        var off = Path.DirectorySeparatorChar + Path.Combine("Mods", Mods.DisabledName, UnderMods(m.Rel));
        return p.EndsWith(off, StringComparison.OrdinalIgnoreCase) ? p[..^off.Length] : Backups.DocsOf(p);
    }

    public static MergeRecord? Info(string docs, ModFile m) => Records(docs).FirstOrDefault(r => r.Merged.Equals(m.Rel, StringComparison.OrdinalIgnoreCase));
    public static MergeRecord? Info(ModFile m) => DocsOf(m) is { } d ? Info(d, m) : null;
    public static bool IsMerged(ModFile m) => Info(m) is not null;
    // the mods in a merged file; null when it is not one (rel: from Documents\...\The Sims 3)
    public static IEnumerable<string>? OriginalsOf(string docs, string rel) => Records(docs).FirstOrDefault(r => r.Merged.Equals(rel, StringComparison.OrdinalIgnoreCase))?.Originals.Select(o => o.Rel);

    // the mods in a merge that hold a resource one of the other files holds too: whom a conflict with the merge is about, in
    // the merge's order (indexes only; an original or file that can't be read is left out)
    public static List<string> Holding(MergeRecord r, IEnumerable<string> others)
    {
        static IEnumerable<(uint, uint, ulong)> Keys(string file) => ModConflicts.Package.Open(file).Entries
            .Where(e => e.Type is not (ModConflicts.TypeKey or ModConflicts.TypeManifest)).Select(e => (e.Type, e.Group, e.Instance));
        var keys = new HashSet<(uint, uint, ulong)>();
        foreach (var f in others)
            try { keys.UnionWith(Keys(f)); } catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { }
        var names = new List<string>();
        foreach (var o in r.Originals)
            try { if (Keys(KeptPath(r, o)).Any(keys.Contains)) names.Add(Path.GetFileNameWithoutExtension(o.Rel)); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { }
        return names;
    }

    // the merged file moved or was renamed (a folder: every merged file under it); merge.json follows
    public static void Moved(string docs, string oldRel, string newRel, bool folder = false)
    {
        foreach (var r in Records(docs))
        {
            if (folder ? !r.Merged.StartsWith(oldRel + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) : !r.Merged.Equals(oldRel, StringComparison.OrdinalIgnoreCase)) continue;
            r.Merged = newRel + r.Merged[oldRel.Length..];
            Fs.WriteAtomic(Path.Combine(r.Dir, "merge.json"), JsonSerializer.Serialize(r, SetupJson.Default.MergeRecord));
        }
    }

    // ---------- split ----------
    // The originals back where they were (switched off when the merged file is), checked by hash; the merged file to the
    // Recycle Bin; the notes back. One the game already loads from elsewhere in Mods never loads twice: the same bytes and the
    // kept copy goes, another version and it goes back off. The restored mods.
    public static List<ModFile> Split(string docs, ModFile merged)
    {
        if (merged.Locked) throw new SetupException("The launcher can't move, rename or remove this file.");
        ModProfiles.CheckCanSwitch(); // (a hunt keeps mods by their places: one moved meanwhile would stay off when it ends)
        lock (Gate)
        {
            // (a change or a split that did not finish is undone first: its record holds the moves to undo)
            Forget(docs);
            var rec = Info(docs, merged) ?? throw new SetupException("This file is not a merge made by the launcher.");
            if (rec.Pending is not null) Undo(docs, rec, null);
            return SplitNow(docs, merged, rec);
        }
    }

    static List<ModFile> SplitNow(string docs, ModFile merged, MergeRecord rec)
    {
        using var log = OpenLog("split", out _);
        log.WriteLine($"split \"{rec.Name}\" {merged.Rel}: {rec.Originals.Count} originals");
        if (Sha(merged.Path) != rec.Sha256) log.WriteLine("the merged file changed since the merge (it goes to the Recycle Bin)");
        var home = merged.Enabled ? Path.Combine(docs, "Mods") : Mods.Disabled(docs);
        var todo = new List<(MergeOriginal O, string From, string To, bool Same, bool On)>();
        var taken = new List<string>();
        var loaded = merged.Enabled ? LoadedPackages(docs).Where(p => !p.Equals(merged.Path, StringComparison.OrdinalIgnoreCase)).ToList() : [];
        foreach (var o in rec.Originals)
        {
            var from = StorePath(rec, o);
            var to = Path.Combine(home, UnderMods(o.Rel));
            var same = File.Exists(to) && Sha(to) == o.Sha256;
            var on = merged.Enabled;
            // (gone from the store: a split that stopped halfway put it back off beside another version, or left the copy the
            // game loads elsewhere)
            if (!same && !File.Exists(from) && loaded.Concat(OffCopies(o.Rel)).FirstOrDefault(p => new FileInfo(p).Length == o.Size && Sha(p) == o.Sha256) is { } back)
                (to, same, on) = (back, true, loaded.Contains(back));
            // (gone from the store but back in its place, by hash: a split that stopped halfway put it back)
            if (!(same && !File.Exists(from)) && (!File.Exists(from) || new FileInfo(from).Length != o.Size || Sha(from) != o.Sha256))
                throw new SetupException("An original of this merge is missing or changed: {0}", o.Rel);
            if (File.Exists(to) && !same) taken.Add(o.Rel);
            // (the game loads it already from elsewhere in Mods: the same bytes stay there alone, another version keeps this one off)
            else if (on && !same && LoadedCopy(loaded, from, o.Rel) is { } other)
            {
                if (other.Same) (to, same) = (other.Path, true);
                else (to, on) = (Mods.Free(Path.Combine(Mods.Disabled(docs), UnderMods(o.Rel))), false);
                log.WriteLine($"{o.Rel} is loaded already as {Path.GetRelativePath(docs, other.Path)}" + (other.Same ? "" : ": it goes back off"));
            }
            todo.Add((o, from, to, same, on));
        }
        if (taken.Count > 0) throw new SetupException("A different file is now where an original should be: {0}", string.Join(", ", taken));

        // the turned-off copies of a mod, under its name or one Mods.Free gave it
        IEnumerable<string> OffCopies(string rel)
        {
            var at = Path.Combine(Mods.Disabled(docs), UnderMods(rel));
            return Directory.Exists(Path.GetDirectoryName(at)) ? Directory.EnumerateFiles(Path.GetDirectoryName(at)!, Path.GetFileNameWithoutExtension(at) + "*" + Path.GetExtension(at)) : [];
        }

        var moved = new List<(string From, string To)>();
        try
        {
            // (written down before the first move: a launcher that ends halfway has the next start put the merge back as it
            // was, never its mods beside it)
            rec.Pending = new MergePending { Split = true, Moves = todo.Where(t => !t.Same).Select(t => new MergeMove(PendingRel(docs, t.From), PendingRel(docs, t.To))).ToList() };
            Save(rec);
            foreach (var t in todo.Where(t => !t.Same))
            {
                Directory.CreateDirectory(Path.GetDirectoryName(t.To)!);
                Fs.Retry(() => File.Move(t.From, t.To));
                moved.Add((t.From, t.To));
                log.WriteLine("restored " + t.O.Rel);
                FailPoint("split");
            }
            // (moved meanwhile: it would stay loaded beside its originals)
            if (!File.Exists(merged.Path)) throw new IOException("the merged file is no longer where it was");
            Recycle(merged.Path);
            log.WriteLine("merged file to the Recycle Bin");
        }
        catch (Exception e)
        {
            log.WriteLine($"failed: {e.Message}");
            var stuck = false;
            for (var i = moved.Count - 1; i >= 0; i--)
                try { var m = moved[i]; Fs.Retry(() => File.Move(m.To, m.From)); }
                catch (Exception x) when (x is IOException or UnauthorizedAccessException) { stuck = true; log.WriteLine($"NOT put back {moved[i].To}: {x.Message}"); }
            // (one not put back stays written down: the next start tries again)
            if (!stuck)
                try { rec.Pending = null; Save(rec); }
                catch (Exception x) when (x is IOException or UnauthorizedAccessException) { log.WriteLine("record not cleared: " + x.Message); }
            Forget(docs);
            throw;
        }
        // (the split is made: nothing left to undo. A record that stays, held by another program, is not undone at the next
        // start either: its merged file is gone)
        try { Fs.Retry(() => File.Delete(Path.Combine(rec.Dir, "merge.json"))); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { log.WriteLine("record not removed: " + e.Message); Engine.Log(e); }
        foreach (var t in todo.Where(t => t.Same))
        {
            Fs.Delete(t.From); // (an identical copy is already in place; read-only or not)
            log.WriteLine("already in place " + t.O.Rel);
        }
        DeleteStore(rec.Dir);
        Forget(docs);
        ModNotes.Forget(merged.Rel);
        ModProfiles.Split(merged.Rel, rec.Originals.Select(o => o.Rel));
        foreach (var o in rec.Originals.Where(o => o.Note is not null && ModNotes.Get(o.Rel) is null)) ModNotes.Put(o.Rel, o.Note!);
        return todo.Select(t => new ModFile(t.To, Path.Combine("Mods", Path.GetRelativePath(t.On ? Path.Combine(docs, "Mods") : Mods.Disabled(docs), t.To)), t.O.Size, Mods.KindOf(t.To), t.On, false)).ToList();
    }
}
