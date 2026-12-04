// Tries to break merging, splitting, taking mods out, putting them back and updating a merge (ApexSetup.Core/ModMerge*.cs):
// a failure and a launcher that ends at every step, locked and read-only files, the same mod in another folder (the same
// bytes or another version), names that differ in case, empty and damaged packages, nested merges and many mods. After each
// one no mod loads twice, none is lost, and none is left off without the result saying so. In temporary folders only.
using System.Security.Cryptography;
using ApexSetup;

static class ModMergeBreakTests
{
    const string Cfg = "Priority 500\nPackedFile Packages/*.package\nPackedFile Packages/*/*.package\n";

    static string Sha(string p) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p)));

    // every file of a game's Documents folder and of its folder in Backups, by place, with its hash (not the folder's id,
    // which a copy does not share, nor what an antivirus puts beside a file for a moment)
    static Dictionary<string, string> Snap(string docs)
    {
        var o = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var (root, tag) in new[] { (docs, ""), (Backups.Of(docs), "[Backups]") }.Where(x => Directory.Exists(x.Item1)))
            foreach (var f in Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories))
                if (!f.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase) && Path.GetFileName(f) != Backups.IdFile) o[tag + Path.GetRelativePath(root, f)] = Sha(f);
        return o;
    }
    static bool Same(Dictionary<string, string> a, Dictionary<string, string> b) => a.Count == b.Count && a.All(x => b.TryGetValue(x.Key, out var v) && v == x.Value);
    static string Diff(Dictionary<string, string> a, Dictionary<string, string> b) =>
        string.Join("; ", a.Keys.Union(b.Keys).Where(k => !a.TryGetValue(k, out var x) || !b.TryGetValue(k, out var y) || x != y)
            .Select(k => (a.ContainsKey(k) ? "" : "+") + (b.ContainsKey(k) ? "" : "-") + k));

    static ModFile M(string docs, string rel, bool on = true) =>
        new(Path.Combine(on ? Path.Combine(docs, "Mods") : Mods.Disabled(docs), rel), Path.Combine("Mods", rel), 0, ModKind.Package, on, false);
    static string P(string name) => Path.Combine("Packages", name + ".package");
    static string Put(string docs, string rel, uint key, string text)
    {
        var path = Path.Combine(docs, "Mods", rel);
        ModMergeTests.Pkg(path, ModMergeTests.Raw(key, key, text));
        return path;
    }
    static string NewDocs(string root, string name)
    {
        var docs = Path.Combine(root, name);
        Directory.CreateDirectory(Path.Combine(docs, "Mods", "Packages"));
        File.WriteAllText(Path.Combine(docs, "Mods", "Resource.cfg"), Cfg);
        return docs;
    }

    // a mod the game loads twice: two loaded packages with the same bytes, or a loaded one whose copy is inside a loaded merge
    // (or inside a merge in it)
    static string? Twice(string docs)
    {
        var mods = Path.Combine(docs, "Mods");
        var loaded = ModMerge.LoadedPackages(docs);
        var shas = loaded.ToDictionary(p => p, Sha, StringComparer.OrdinalIgnoreCase);
        if (shas.GroupBy(x => x.Value).FirstOrDefault(g => g.Count() > 1) is { } same)
            return "the same bytes load from " + string.Join(", ", same.Select(x => Path.GetRelativePath(docs, x.Key)));
        HashSet<string> Inside(string rel)
        {
            var set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var o in ModMerge.Info(docs, new ModFile(Path.Combine(docs, rel), rel, 0, ModKind.Package, true, false))?.Originals ?? [])
            {
                set.Add(o.Sha256);
                set.UnionWith(Inside(o.Rel));
            }
            return set;
        }
        foreach (var p in loaded)
            if (Inside(Path.Combine("Mods", Path.GetRelativePath(mods, p))) is { Count: > 0 } inside && loaded.FirstOrDefault(q => q != p && inside.Contains(shas[q])) is { } twin)
                return $"{Path.GetRelativePath(docs, twin)} loads beside its copy inside {Path.GetRelativePath(docs, p)}";
        return null;
    }

    // every one of these files is still somewhere in the game's folders (on, off or kept by a merge)
    static string? Lost(string docs, IEnumerable<string> shas)
    {
        var have = Snap(docs).Values.ToHashSet(StringComparer.OrdinalIgnoreCase);
        var gone = shas.Where(s => !have.Contains(s)).ToList();
        return gone.Count == 0 ? null : $"{gone.Count} mods lost";
    }

    // a copy of a Documents folder and its folder in Backups, as a launcher that ends there leaves it (a file still being
    // written can't be copied: nothing reads a part of one)
    static void Shot(string from, string to)
    {
        foreach (var (a, b) in new[] { (Backups.Of(from), Backups.Of(to)), (from, to) }.Where(x => Directory.Exists(x.Item1)))
            foreach (var f in Directory.EnumerateFiles(a, "*", SearchOption.AllDirectories))
                try { var t = Path.Combine(b, Path.GetRelativePath(a, f)); Directory.CreateDirectory(Path.GetDirectoryName(t)!); File.Copy(f, t); }
                catch (IOException) { }
    }
    // the next start of the launcher: what the run that ended left is older than it
    static void Restart(string docs)
    {
        foreach (var f in new[] { docs, Backups.Of(docs) }.Where(Directory.Exists).SelectMany(d => Directory.EnumerateFiles(d, "*.tmp-*", SearchOption.AllDirectories)))
            try { File.SetLastWriteTime(f, DateTime.Now.AddDays(-1)); } catch (IOException) { }
        ModMerge.Recover(docs);
    }

    // act on a copy of docs, stopped at each FailPoint and Recycle call in turn: as a failure, which leaves the copy as it was,
    // and as a launcher that ends there, whose next start leaves it as it was or done whole (done: why not, or null)
    static void Stops(Action<bool, string> check, string label, string home, string docs, Action<string> act, Func<string, string?> done)
    {
        var before = Snap(docs);
        var bad = new List<string>();
        var bin = ModMerge.Recycle;
        var stop = 1;
        for (; stop < 400; stop++)
        {
            var work = Path.Combine(home, $"{label} {stop}");
            var crash = work + " ended";
            Shot(docs, work);
            var (calls, ended, failed) = (0, false, false);
            ModMerge.FailPoint = _ => { if (++calls != stop) return; ended = true; Shot(work, crash); throw new IOException("injected"); };
            ModMerge.Recycle = p => { if (++calls == stop) { ended = true; Shot(work, crash); } bin(p); };
            try { act(work); }
            catch (IOException e) when (e.Message == "injected") { failed = true; }
            catch (Exception e) { failed = true; bad.Add($"stop {stop}: {e.GetType().Name} {e.Message}"); }
            finally { ModMerge.FailPoint = _ => { }; ModMerge.Recycle = bin; }
            if (failed && !Same(before, Snap(work))) bad.Add($"stop {stop}: a failure left {Diff(before, Snap(work))}");
            else if (failed && Twice(work) is { } t) bad.Add($"stop {stop}: a failure left {t}");
            else if (!failed && done(work) is { } why) bad.Add($"stop {stop}: done, but {why}");
            if (ended)
            {
                Restart(crash);
                if (!Same(before, Snap(crash)) && done(crash) is { } why2) bad.Add($"stop {stop}: the next start left {Diff(before, Snap(crash))}: {why2}");
                else if (Twice(crash) is { } t2) bad.Add($"stop {stop}: the next start left {t2}");
            }
            if (!ended) break;
        }
        check(bad.Count == 0 && stop > 1, $"{label}: a failure and a launcher that ends at each of {stop - 1} points leave it as it was or done whole {string.Join(" | ", bad.Take(4))}");
    }

    public static void Run(Action<bool, string> check)
    {
        var root = Path.Combine(Path.GetTempPath(), "ApexMergeBreak-" + Guid.NewGuid().ToString("N")[..8]);
        var (oldLocal, oldRecycle, oldDelay) = (Paths.LocalAppData, ModMerge.Recycle, Fs.RetryDelay);
        var recycled = Path.Combine(root, "Recycle");
        try
        {
            Paths.LocalAppData = Path.Combine(root, "Local");
            ModNotes.Reload();
            Fs.RetryDelay = TimeSpan.FromMilliseconds(1);
            Directory.CreateDirectory(recycled);
            ModMerge.Recycle = p => File.Move(p, Path.Combine(recycled, Guid.NewGuid().ToString("N")));
            bool Binned(string sha) => Directory.EnumerateFiles(recycled).Any(f => Sha(f) == sha);
            List<ModFile> Ms(string docs, params string[] names) => names.Select(n => M(docs, P(n))).ToList();
            ModFile Merge(string docs, string name, params string[] names) => ModMerge.Run(ModMerge.Plan(docs, Ms(docs, names), name, "Packages", false), null, default).Merged;
            // the merge split, and the folder as it was before it
            string? SplitBack(string docs, string name, Dictionary<string, string> was)
            {
                try { ModMerge.Split(docs, M(docs, P(name))); }
                catch (Exception e) when (e is IOException or SetupException) { return "it does not split: " + e.Message; }
                return Twice(docs) ?? (Same(was, Snap(docs)) ? null : "the split left " + Diff(was, Snap(docs)));
            }

            // ---------- a merge made, split, taken apart and updated, stopped at every step ----------
            {
                var docs = NewDocs(root, "RunBase");
                foreach (var (n, k) in new[] { ("alpha", 1u), ("bravo", 2u), ("charlie", 3u), ("xray", 4u) }) Put(docs, P(n), k, n);
                var pre = Snap(docs);
                Stops(check, "merge run", root, docs, w => Merge(w, "Pack", "alpha", "bravo", "charlie"),
                    w => Twice(w) ?? (ModMerge.Info(w, M(w, P("Pack"))) is null ? "no record" : SplitBack(w, "Pack", pre)));

                Merge(docs, "Pack", "alpha", "bravo", "charlie");
                Stops(check, "merge split", root, docs, w => ModMerge.Split(w, M(w, P("Pack"))),
                    w => Twice(w) ?? (Same(pre, Snap(w)) ? null : "not as before the merge: " + Diff(pre, Snap(w))));
                // a launcher that ends just after the merged file went to the Recycle Bin, and a record another program holds
                // as the split ends: the next start keeps the split, every mod loaded and nothing of the merge left
                {
                    var bin = ModMerge.Recycle;
                    var (work, crash, held) = (Path.Combine(root, "split recycled"), Path.Combine(root, "split recycled ended"), Path.Combine(root, "split held"));
                    Shot(docs, work);
                    Shot(docs, held);
                    ModMerge.Recycle = p => { bin(p); Shot(work, crash); };
                    try { ModMerge.Split(work, M(work, P("Pack"))); }
                    finally { ModMerge.Recycle = bin; }
                    Restart(crash);
                    FileStream? record = null;
                    ModMerge.FailPoint = x => record ??= new FileStream(Path.Combine(ModMerge.Folder(held), "Pack", "merge.json"), FileMode.Open, FileAccess.Read, FileShare.Read);
                    try { ModMerge.Split(held, M(held, P("Pack"))); }
                    finally { ModMerge.FailPoint = _ => { }; record?.Dispose(); }
                    var keptRecord = File.Exists(Path.Combine(ModMerge.Folder(held), "Pack", "merge.json"));
                    Restart(held);
                    check(Same(pre, Snap(crash)) && keptRecord && Same(pre, Snap(held)),
                        $"merge split: ended after the Recycle Bin or its record held, the split stays made | {Diff(pre, Snap(crash))} | {keptRecord} {Diff(pre, Snap(held))}");
                }
                var a = Sha(Path.Combine(ModMerge.Folder(docs), "Pack", "alpha.package"));
                Stops(check, "merge take out", root, docs, w => ModMerge.TakeOut(w, M(w, P("Pack")), [Path.Combine("Mods", P("alpha"))]),
                    w => Twice(w) ?? Lost(w, pre.Values) ?? (File.Exists(Path.Combine(w, "Mods", P("alpha"))) && Sha(Path.Combine(w, "Mods", P("alpha"))) == a && ModMerge.Info(w, M(w, P("Pack"))) is { Originals.Count: 2, Pending: null } ? null : "a is not back on beside a merge of b and c"));

                // a newer version of a beside the merge: the update takes its place, the old one goes to the Recycle Bin
                var v2 = Put(docs, P("alpha v2"), 1, "alpha two");
                File.SetLastWriteTimeUtc(v2, DateTime.UtcNow.AddDays(1));
                var hV2 = Sha(v2);
                Stops(check, "merge update", root, docs, w => ModMerge.Update(w, ModMerge.Updates(w, [M(w, P("alpha v2"))])),
                    w => Twice(w) ?? (!File.Exists(Path.Combine(w, "Mods", P("alpha v2"))) && ModMerge.Info(w, M(w, P("Pack"))) is { Pending: null } r && r.Originals.Any(o => o.Sha256.Equals(hV2, StringComparison.OrdinalIgnoreCase)) && Binned(a)
                        ? null : "a v2 did not take a's place"));
            }

            // ---------- a merge inside a merge ----------
            {
                var docs = NewDocs(root, "NestBase");
                foreach (var (n, k) in new[] { ("alpha", 1u), ("bravo", 2u), ("charlie", 3u) }) Put(docs, P(n), k, n);
                var pre = Snap(docs);
                Merge(docs, "Inner", "alpha", "bravo");
                var inner = Snap(docs);
                Merge(docs, "Outer", "Inner", "charlie");
                check(Twice(docs) is null && Lost(docs, pre.Values) is null && ModMerge.Orphans(docs).Count == 0, "merge break: a merge inside a merge loads each mod once and is no removed merge");
                // (a copy of a mod the inner merge keeps is no new input: it would load twice)
                var copy = Path.Combine(docs, "Mods", "Packages", "Other", "ALPHA.PACKAGE");
                Directory.CreateDirectory(Path.GetDirectoryName(copy)!);
                File.Copy(Path.Combine(ModMerge.Folder(docs), "Inner", "alpha.package"), copy);
                Put(docs, P("delta"), 5, "delta");
                var again = ModMerge.Plan(docs, [M(docs, Path.Combine("Packages", "Other", "ALPHA.PACKAGE")), M(docs, P("delta"))], "Again", "Packages", false);
                check(again.Skipped.Any(s => s.Mod.Name == "ALPHA.PACKAGE" && s.Reason.Key == "A copy is also inside {0}."), "merge break: a copy of a mod inside a merge inside a merge stays out of a new one");
                File.Delete(copy);
                File.Delete(Path.Combine(docs, "Mods", P("delta")));
                Stops(check, "nested split", root, docs, w => ModMerge.Split(w, M(w, P("Outer"))),
                    w => Twice(w) ?? (ModMerge.IsMerged(M(w, P("Inner"))) ? SplitBack(w, "Inner", pre) : "the inner merge is no merge"));
                Stops(check, "nested take out", root, docs, w => ModMerge.TakeOut(w, M(w, P("Outer")), [Path.Combine("Mods", P("Inner"))]),
                    w => Twice(w) ?? (ModMerge.Info(w, M(w, P("Inner"))) is { Pending: null } ? null : "the inner merge is no merge"));
                ModMerge.Split(docs, M(docs, P("Outer")));
                check(Same(inner, Snap(docs)) && SplitBack(docs, "Inner", pre) is null, "merge break: a merge split out of another one splits again into its mods");
            }

            // ---------- the same mod listed twice, or under a name that differs in case ----------
            {
                var docs = NewDocs(root, "TwiceIn");
                foreach (var (n, k) in new[] { ("alpha", 1u), ("bravo", 2u) }) Put(docs, P(n), k, n);
                var pre = Snap(docs);
                var upper = M(docs, P("A"));
                var plan = ModMerge.Plan(docs, [M(docs, P("alpha")), upper, M(docs, P("bravo")), M(docs, P("alpha"))], "Pack", "Packages", false);
                check(plan.Inputs.Count == 2 && plan.CanRun, "merge break: a mod listed twice, or with its name in other case, goes in once " + plan.Inputs.Count);
                var threw = "";
                try { ModMerge.Run(plan, null, default); } catch (Exception e) { threw = e.Message; }
                check(threw == "" && Twice(docs) is null && SplitBack(docs, "Pack", pre) is null, "merge break: a merge of a mod listed twice runs and splits back whole " + threw);
                var one = ModMerge.Plan(docs, [M(docs, P("alpha")), upper], "Pack", "Packages", false);
                check(!one.CanRun && Same(pre, Snap(docs)), "merge break: one mod listed twice is no merge");
            }

            // ---------- empty, cut short and damaged packages ----------
            {
                var docs = NewDocs(root, "Damaged");
                foreach (var (n, k) in new[] { ("alpha", 1u), ("bravo", 2u) }) Put(docs, P(n), k, n);
                File.WriteAllBytes(Path.Combine(docs, "Mods", P("empty")), []);
                File.WriteAllBytes(Path.Combine(docs, "Mods", P("short")), "DBPF"u8.ToArray());
                File.WriteAllBytes(Path.Combine(docs, "Mods", P("junk")), Enumerable.Range(0, 400).Select(i => (byte)(i * 7)).ToArray());
                var pre = Snap(docs);
                var plan = ModMerge.Plan(docs, Ms(docs, "alpha", "empty", "short", "junk", "bravo"), "Pack", "Packages", false);
                check(plan.Inputs.Count == 2 && plan.Skipped.Count == 3 && plan.Skipped.All(s => s.Reason.Key.StartsWith("Can't read")), "merge break: empty and damaged packages stay out of a merge, each with its reason");
                ModMerge.Run(plan, null, default);
                check(Twice(docs) is null && File.Exists(Path.Combine(docs, "Mods", P("junk"))) && SplitBack(docs, "Pack", pre) is null, "merge break: damaged packages stay where they are through a merge and its split");
            }

            // ---------- locked files: the step that meets one fails, and nothing is left half done ----------
            {
                var docs = NewDocs(root, "Locked");
                foreach (var (n, k) in new[] { ("alpha", 1u), ("bravo", 2u), ("charlie", 3u) }) Put(docs, P(n), k, n);
                var pre = Snap(docs);
                // (held open for reading after the check: the move fails)
                FileStream? held = null;
                ModMerge.FailPoint = x => { if (x == "verify") held ??= new FileStream(Path.Combine(docs, "Mods", P("charlie")), FileMode.Open, FileAccess.Read, FileShare.Read); };
                var failed = false;
                try { Merge(docs, "Pack", "alpha", "bravo", "charlie"); } catch (IOException) { failed = true; }
                finally { ModMerge.FailPoint = _ => { }; held?.Dispose(); }
                check(failed && Same(pre, Snap(docs)) && Twice(docs) is null, "merge break: a mod held open during the move: the merge fails and every mod is back " + Diff(pre, Snap(docs)));

                Merge(docs, "Pack", "alpha", "bravo", "charlie");
                var merged = Snap(docs);
                foreach (var (what, path) in new[] { ("a kept mod", Path.Combine(ModMerge.Folder(docs), "Pack", "charlie.package")), ("the merged file", Path.Combine(docs, "Mods", P("Pack"))) })
                {
                    using (new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
                        failed = Throws(() => ModMerge.Split(docs, M(docs, P("Pack"))));
                    check(failed && Same(merged, Snap(docs)) && Twice(docs) is null && ModMerge.Info(docs, M(docs, P("Pack"))) is { Pending: null }, $"merge break: {what} held open: the split fails and the merge is as it was " + Diff(merged, Snap(docs)));
                    using (new FileStream(Path.Combine(ModMerge.Folder(docs), "Pack", "alpha.package"), FileMode.Open, FileAccess.Read, FileShare.Read))
                        failed = Throws(() => ModMerge.TakeOut(docs, M(docs, P("Pack")), [Path.Combine("Mods", P("alpha"))]));
                    check(failed && Same(merged, Snap(docs)) && Twice(docs) is null, $"merge break: a kept mod held open: taking it out fails and the merge is as it was");
                }
                check(SplitBack(docs, "Pack", pre) is null, "merge break: once let go, the merge splits back whole");
            }

            // ---------- read-only mods ----------
            {
                var docs = NewDocs(root, "ReadOnly");
                foreach (var (n, k) in new[] { ("alpha", 1u), ("bravo", 2u) }) File.SetAttributes(Put(docs, P(n), k, n), FileAttributes.ReadOnly);
                var shas = Snap(docs).Values.ToList();
                var pack = Merge(docs, "Pack", "alpha", "bravo");
                // the same bytes back at a's place (a split cut short, or the player): the kept copy goes, read-only or not
                File.Copy(Path.Combine(ModMerge.Folder(docs), "Pack", "alpha.package"), Path.Combine(docs, "Mods", P("alpha")));
                var why = "";
                try { ModMerge.Split(docs, pack); } catch (Exception e) { why = e.Message; }
                check(why == "" && Twice(docs) is null && Lost(docs, shas) is null && !Directory.Exists(Path.Combine(ModMerge.Folder(docs), "Pack")), "merge break: a read-only mod already back at its place: the split finishes " + why);

                // a merge whose file is gone, its read-only mod loaded elsewhere with the same bytes: put back finishes
                foreach (var f in Directory.GetFiles(Path.Combine(docs, "Mods", "Packages"))) File.SetAttributes(f, FileAttributes.ReadOnly);
                pack = Merge(docs, "Pack", "alpha", "bravo");
                var other = Path.Combine(docs, "Mods", "Packages", "Other", "alpha.package");
                Directory.CreateDirectory(Path.GetDirectoryName(other)!);
                File.Copy(Path.Combine(ModMerge.Folder(docs), "Pack", "alpha.package"), other);
                File.Delete(pack.Path);
                why = "";
                try { ModMerge.PutBack(docs, ModMerge.Orphans(docs).Single()); } catch (Exception e) { why = e.Message; }
                check(why == "" && Twice(docs) is null && Lost(docs, shas) is null && ModMerge.Orphans(docs).Count == 0, "merge break: put back of a read-only mod loaded elsewhere finishes " + why);
                File.SetAttributes(other, FileAttributes.Normal);
                File.Move(other, Path.Combine(docs, "Mods", P("alpha")));

                // a read-only file from outside Mods replaces a mod, and the change fails at its end: undone whole
                pack = Merge(docs, "Pack", "alpha", "bravo");
                var outside = Path.Combine(root, "Downloads", "alpha new.package");
                ModMergeTests.Pkg(outside, ModMergeTests.Raw(1, 1, "alpha new"));
                File.SetAttributes(outside, FileAttributes.ReadOnly);
                var before = Snap(docs);
                var edit = new MergeEdit();
                edit.Replace[Path.Combine("Mods", P("alpha"))] = ModMerge.Outside(outside);
                var copiedReadOnly = false;
                ModMerge.FailPoint = x =>
                {
                    if (x != "commit") return;
                    copiedReadOnly = File.GetAttributes(Path.Combine(ModMerge.Folder(docs), "Pack", "alpha new.package")).HasFlag(FileAttributes.ReadOnly);
                    throw new IOException("injected");
                };
                why = "";
                try { ModMerge.Edit(docs, pack, edit); } catch (Exception e) { why = e.Message; }
                finally { ModMerge.FailPoint = _ => { }; }
                check(copiedReadOnly && why == "injected" && Same(before, Snap(docs)) && ModMerge.Info(docs, pack) is { Pending: null } && File.Exists(outside), "merge break: a read-only file copied in by a failed change is taken out again " + why + " " + Diff(before, Snap(docs)));
                ModMerge.Split(docs, pack);

                // a read-only mod turned on where the same bytes are already: the turned-off copy goes
                var off = Path.Combine(Mods.Disabled(docs), P("alpha"));
                Directory.CreateDirectory(Path.GetDirectoryName(off)!);
                File.Copy(Path.Combine(docs, "Mods", P("alpha")), off);
                File.SetAttributes(off, FileAttributes.ReadOnly);
                why = "";
                try { Mods.SetEnabled(M(docs, P("alpha"), false), true, docs); } catch (Exception e) { why = e.Message; }
                check(why == "" && !File.Exists(off) && Twice(docs) is null && Lost(docs, shas) is null, "merge break: a read-only mod turned on beside its same bytes finishes " + why);
            }

            // ---------- the same mod in another folder, the same bytes or another version, its name in other case ----------
            {
                var docs = NewDocs(root, "Twins");
                var packages = Path.Combine(docs, "Mods", "Packages");
                // (alpha and bravo at their places, nothing else)
                void Reset()
                {
                    foreach (var d in new[] { packages, Mods.Disabled(docs) }.Where(Directory.Exists)) Fs.DeleteClear(d);
                    foreach (var (n, k) in new[] { ("alpha", 1u), ("bravo", 2u) }) Put(docs, P(n), k, n);
                }
                Reset();
                var shas = Snap(docs).Values.ToList();
                foreach (var (kind, sameBytes) in new[] { ("the same bytes", true), ("another version", false) })
                {
                    var twin = Path.Combine(packages, "Other", sameBytes ? "ALPHA.PACKAGE" : "Alpha v2.package");
                    ModFile Pack()
                    {
                        Reset();
                        var m = Merge(docs, "Pack", "alpha", "bravo");
                        Directory.CreateDirectory(Path.GetDirectoryName(twin)!);
                        if (sameBytes) File.Copy(Path.Combine(ModMerge.Folder(docs), "Pack", "alpha.package"), twin);
                        else ModMergeTests.Pkg(twin, ModMergeTests.Raw(1, 1, "alpha two"));
                        return m;
                    }
                    var all = shas.ToList();
                    if (!sameBytes) { var t = Path.Combine(root, "twin.package"); ModMergeTests.Pkg(t, ModMergeTests.Raw(1, 1, "alpha two")); all.Add(Sha(t)); }
                    // (alpha's turned-off copies)
                    string[] Off() => Directory.Exists(Mods.Disabled(docs)) ? Directory.GetFiles(Mods.Disabled(docs), "alpha*.package", SearchOption.AllDirectories) : [];

                    // a split: alpha never loads beside its twin, and one put back off is returned as off
                    var back = ModMerge.Split(docs, Pack());
                    var a = back.Single(m => Path.GetFileName(m.Rel).Equals("alpha.package", StringComparison.OrdinalIgnoreCase));
                    check(Twice(docs) is null && Lost(docs, all) is null && (sameBytes ? a.Path.Equals(twin, StringComparison.OrdinalIgnoreCase) && a.Enabled && Off().Length == 0 : !a.Enabled && Off().SequenceEqual([a.Path])),
                        $"merge break: split beside {kind} in another folder: loaded once, and one left off is said to be off");

                    // taken out: the same bytes and the kept copy goes to the Recycle Bin, another version and it comes back off
                    var took = ModMerge.TakeOut(docs, Pack(), [Path.Combine("Mods", P("alpha"))]);
                    check(Twice(docs) is null && Lost(docs, all) is null && took.Remerged is null && took.Back.Any(m => m.Name == "bravo.package" && m.Enabled)
                        && (sameBytes ? took.Back.All(m => m.Name != "alpha.package") && Off().Length == 0 : took.Back.Single(m => m.Name == "alpha.package") is { Enabled: false } off && Off().SequenceEqual([off.Path])),
                        $"merge break: taken out beside {kind} in another folder: loaded once, and one left off is said to be off");

                    // put back after the merged file was deleted by hand
                    File.Delete(Pack().Path);
                    var n = ModMerge.PutBack(docs, ModMerge.Orphans(docs).Single());
                    check(n == 2 && Twice(docs) is null && Lost(docs, all) is null && ModMerge.Orphans(docs).Count == 0 && File.Exists(Path.Combine(packages, "bravo.package"))
                        && (sameBytes ? Off().Length == 0 && !File.Exists(Path.Combine(packages, "alpha.package")) : Off().Length == 1),
                        $"merge break: put back beside {kind} in another folder: loaded once, another version off");
                }
            }

            // ---------- many mods: a launcher that ends halfway through the move ----------
            {
                var docs = NewDocs(root, "Many");
                var names = Enumerable.Range(0, 160).Select(i => $"m{i:000}").ToArray();
                for (var i = 0; i < names.Length; i++) Put(docs, P(names[i]), 1000u + (uint)i, names[i]);
                var pre = Snap(docs);
                var crash = Path.Combine(root, "Many ended");
                var moves = 0;
                ModMerge.FailPoint = x => { if (x == "move" && ++moves == 80) { Shot(docs, crash); throw new IOException("injected"); } };
                var failed = false;
                try { Merge(docs, "Pack", names); } catch (IOException) { failed = true; }
                finally { ModMerge.FailPoint = _ => { }; }
                Restart(crash);
                check(failed && Same(pre, Snap(docs)) && Same(pre, Snap(crash)) && Twice(crash) is null, "merge break: 160 mods, stopped at the 80th move as a failure and as a launcher that ends: every mod back " + Diff(pre, Snap(crash)));
                Merge(docs, "Pack", names);
                check(Twice(docs) is null && ModMerge.Info(docs, M(docs, P("Pack")))?.Originals.Count == 160 && SplitBack(docs, "Pack", pre) is null, "merge break: 160 mods merged and split back whole");
            }
        }
        finally
        {
            ModMerge.FailPoint = _ => { };
            (ModMerge.Recycle, Fs.RetryDelay, Paths.LocalAppData) = (oldRecycle, oldDelay, oldLocal);
            ModNotes.Reload();
            try { Fs.DeleteClear(root); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Console.WriteLine("  (temp folder stays: " + e.Message + ")"); }
        }
    }

    static bool Throws(Action a)
    {
        try { a(); return false; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or SetupException) { return true; }
    }
}
