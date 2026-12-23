// Tries to break turning mods on and off, the problem-mod hunt, load order, priority, the uninstall's put-back, the
// duplicate-assembly check and the conflict scan (ApexSetup.Core/Mods.cs, ModHunt.cs, ModLoadOrder.cs, ModPriority.cs,
// ModChecks.cs, ModConflicts.cs): held, read-only, empty and damaged files, copies with the same and other bytes, names in
// other case, Resource.cfg lines with comments, a run stopped halfway, many files. After each one no mod loads twice, none
// is lost, and none is left off without an error saying so. In temporary folders only.
using System.Security.Cryptography;
using System.Text;
using ApexSetup;

static class ModHuntBreakTests
{
    const uint Xml = 0x0333406C;
    const string Cfg = "Priority 500\nPackedFile Packages/*.package\nPackedFile Packages/*/*.package\nPriority 1000\nPackedFile Overrides/*.package\nPackedFile Overrides/*/*.package\n";

    static byte[] Pkg(ulong key, string text) => ModAddTests.Pkg((Xml, key, text));
    static bool Throws<T>(Action a) where T : Exception { try { a(); return false; } catch (T) { return true; } }

    // every package file the player has, on or off, by content (a mod lost or copied shows here)
    static List<string> All(string docs) => new[] { Path.Combine(docs, "Mods"), Mods.Disabled(docs) }.Where(Directory.Exists)
        .SelectMany(d => Directory.EnumerateFiles(d, "*.package", SearchOption.AllDirectories))
        .Select(f => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(f)))).Order().ToList();

    public static void Run(Action<bool, string> check)
    {
        var root = Path.Combine(Path.GetTempPath(), "apex-huntbreak-" + Guid.NewGuid().ToString("N"));
        var (oldLocal, oldDelay) = (Paths.LocalAppData, Fs.RetryDelay);
        try
        {
            Paths.LocalAppData = Path.Combine(root, "Local");
            ModNotes.Reload();
            ModProfiles.Reload();
            Fs.RetryDelay = TimeSpan.FromMilliseconds(1);
            var docs = Path.Combine(root, "Docs");
            var mods = Path.Combine(docs, "Mods");
            var bin = Path.Combine(root, "Game", "Game", "Bin");
            Directory.CreateDirectory(bin);
            var game = new Game(Path.Combine(root, "Game"), bin, "TS3W.exe", Edition.Steam, "1.67.2");
            Directory.CreateDirectory(Path.Combine(mods, "Packages"));
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), Cfg);
            var off = Mods.Disabled(docs);
            string Put(string rel, byte[] data, bool on = true) { var p = Path.Combine(on ? mods : off, rel); Directory.CreateDirectory(Path.GetDirectoryName(p)!); File.WriteAllBytes(p, data); return p; }
            List<ModFile> List() => Mods.List(game, docs, kinds: false);
            ModFile At(string path) => List().Single(m => m.Path.Equals(path, StringComparison.OrdinalIgnoreCase));
            void Clear() { foreach (var d in new[] { mods, off }.Where(Directory.Exists)) foreach (var f in Directory.EnumerateFiles(d, "*.package", SearchOption.AllDirectories).ToList()) { File.SetAttributes(f, FileAttributes.Normal); File.Delete(f); } }
            static bool Held(string path, Action a)
            {
                using var h = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.None);
                try { a(); return false; } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return true; }
            }

            // ---------- turning on ----------

            // two copies with the same bytes, both off, ticked and turned on together: one comes on, the other is refused
            var a1 = Put(@"Packages\A\twin.package", Pkg(1, "twin"), on: false);
            var a2 = Put(@"Packages\B\twin.package", Pkg(1, "twin"), on: false);
            var all0 = All(docs);
            var loaded = ModMerge.LoadedPackages(docs);
            var firstOn = Mods.SetEnabled(At(a1), true, docs, loaded);
            var secondRefused = Throws<SetupException>(() => Mods.SetEnabled(At(a2), true, docs, loaded));
            check(File.Exists(firstOn) && secondRefused && File.Exists(a2) && ModAddBreakTests.Twice(docs) == "" && All(docs).SequenceEqual(all0),
                "on: two off copies with the same bytes turned on together: one comes on, the other is refused and stays off");
            Clear();

            // another version (same name, a resource in common) loaded from another folder: refused
            Put(@"Packages\Sub\ver.package", Pkg(2, "v2"));
            var v1 = Put(@"Packages\ver.package", Pkg(2, "v1"), on: false);
            check(Throws<SetupException>(() => Mods.SetEnabled(At(v1), true, docs, ModMerge.LoadedPackages(docs))) && File.Exists(v1) && ModAddBreakTests.Twice(docs) == "",
                "on: an older version is refused while another version loads from another folder");
            Clear();

            // a Resource.cfg line with a comment after it still reads its folder: a copy there counts as loaded
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), "Priority 500\nPackedFile Packages/*.package   # mine\nPackedFile Packages/*/*.package # subfolders\n");
            Put(@"Packages\Sub\cmt.package", Pkg(3, "same"));
            var c1 = Put(@"Packages\cmt.package", Pkg(3, "same"), on: false);
            check(ModMerge.LoadedPackages(docs).Count == 1 && Throws<SetupException>(() => Mods.SetEnabled(At(c1), true, docs, ModMerge.LoadedPackages(docs)))
                && File.Exists(c1) && ModAddBreakTests.Twice(docs) == "",
                "on: a folder read by a Resource.cfg line with a comment counts as loaded, so a copy there is never turned on twice");
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), Cfg);
            Clear();

            // read-only: off and on move it; the same bytes already back at its place and the read-only off copy goes
            var ro = Put(@"Packages\ro.package", Pkg(4, "ro"));
            File.SetAttributes(ro, FileAttributes.ReadOnly);
            var roOff = Mods.SetEnabled(At(ro), false, docs);
            var roOn = Mods.SetEnabled(At(roOff), true, docs, ModMerge.LoadedPackages(docs));
            var roOff2 = Mods.SetEnabled(At(roOn), false, docs);
            File.WriteAllBytes(ro, Pkg(4, "ro"));
            var roBack = Mods.SetEnabled(At(roOff2), true, docs, ModMerge.LoadedPackages(docs));
            check(roOn == ro && roBack == ro && !File.Exists(roOff2) && File.Exists(ro) && List().Count(m => m.Name == "ro.package") == 1,
                "on: a read-only mod turns off and on; with the same bytes back at its place its off copy goes, one copy left");
            Clear();

            // the same name in other case at its place: other bytes refused, the same bytes leave one copy
            var low = Put(@"Packages\case.package", Pkg(5, "new"));
            var up = Put(@"Packages\CASE.package", Pkg(5, "old"), on: false);
            check(Throws<SetupException>(() => Mods.SetEnabled(At(up), true, docs, ModMerge.LoadedPackages(docs))) && File.Exists(up) && File.Exists(low),
                "on: another version at its place under a name in other case is refused, both kept");
            File.WriteAllBytes(up, Pkg(5, "new"));
            Mods.SetEnabled(At(up), true, docs, ModMerge.LoadedPackages(docs));
            check(!File.Exists(up) && List().Count(m => m.Name.Equals("case.package", StringComparison.OrdinalIgnoreCase)) == 1 && ModAddBreakTests.Twice(docs) == "",
                "on: the same bytes at its place under a name in other case: one copy left, loaded once");
            Clear();

            // empty and damaged files: turned on beside a loaded one of the same name, nothing thrown, nothing lost
            Put(@"Packages\Sub\empty.package", []);
            var e1 = Put(@"Packages\empty.package", [], on: false);
            Put(@"Packages\Sub\junk.package", Encoding.ASCII.GetBytes("DBPF not really"));
            var j1 = Put(@"Packages\junk.package", Encoding.ASCII.GetBytes("DBPF also not"), on: false);
            var allE = All(docs);
            var eOn = Mods.SetEnabled(At(e1), true, docs, ModMerge.LoadedPackages(docs));
            var jOn = Mods.SetEnabled(At(j1), true, docs, ModMerge.LoadedPackages(docs));
            check(File.Exists(eOn) && File.Exists(jOn) && All(docs).SequenceEqual(allE), "on: empty and damaged packages turn on without an error, none lost");
            Clear();

            // held by another program: the switch fails with an error, the file stays where it was
            var held = Put(@"Packages\held.package", Pkg(6, "held"), on: false);
            check(Held(held, () => Mods.SetEnabled(At(held), true, docs, ModMerge.LoadedPackages(docs))) && File.Exists(held) && !File.Exists(Path.Combine(mods, @"Packages\held.package")),
                "on: a mod held by another program fails with an error and stays off where it was");
            Clear();

            // ---------- the uninstall's put-back ----------

            // a held mod among many: every other one comes back, the held one stays off and the error says so
            var many = Enumerable.Range(0, 6).Select(i => Put($@"Packages\m{i}.package", Pkg((ulong)(10 + i), $"m{i}"), on: false)).ToList();
            var allM = All(docs);
            var eaThrew = Held(many[2], () => Mods.EnableAll(game, docs));
            check(eaThrew && Enumerable.Range(0, 6).Where(i => i != 2).All(i => File.Exists(Path.Combine(mods, $@"Packages\m{i}.package"))) && File.Exists(many[2]) && All(docs).SequenceEqual(allM),
                "uninstall: a mod held by another program stays off and says so; every other mod still comes back");
            Mods.EnableAll(game, docs);
            check(List().All(m => m.Enabled) && !Directory.Exists(off) && All(docs).SequenceEqual(allM), "uninstall: run again once let go, the last one comes back and the off folder goes");
            Clear();

            // the same bytes loaded elsewhere, another version at its place, two off copies of one mod: never two loaded, none lost
            Put(@"Packages\Sub\dup.package", Pkg(20, "dup"));
            Put(@"Packages\dup.package", Pkg(20, "dup"), on: false);
            Put(@"Packages\place.package", Pkg(21, "new"));
            Put(@"Packages\place.package", Pkg(21, "old"), on: false);
            Put(@"Packages\X\pair.package", Pkg(22, "pair"), on: false);
            Put(@"Packages\Y\pair.package", Pkg(22, "pair"), on: false);
            var allU = All(docs);
            Mods.EnableAll(game, docs);
            check(ModAddBreakTests.Twice(docs) == "" && All(docs).SequenceEqual(allU) && List().Count(m => m.Name == "pair.package" && m.Enabled) == 1
                && File.ReadAllText(Path.Combine(mods, @"Packages\place.package")).Contains("new"),
                "uninstall: copies loaded elsewhere and other versions at a mod's place stay off, kept; two off copies come back as one");
            Clear();

            // ---------- the hunt ----------

            // many mods: the one that holds the problem is found, everything back as it was
            var pkgs = Enumerable.Range(0, 64).Select(i => Put($@"Packages\{(i % 3 == 0 ? @"S\" : "")}h{i:00}.package", Pkg((ulong)(100 + i), $"h{i}"))).ToList();
            var wasOff = Put(@"Packages\was-off.package", Pkg(99, "off"), on: false);
            File.SetAttributes(pkgs[7], FileAttributes.ReadOnly);
            var allH = All(docs);
            var culprit = pkgs[41];
            bool On(string p) => File.Exists(p);
            var st = ModHunt.Start(List(), docs);
            var rounds = 1;
            while (st is { Suspects.Count: > 1 } && rounds < 12) { st = ModHunt.Answer(On(culprit), List(), docs); rounds++; }
            check(st is not null && ModHunt.Found(st) == Path.GetRelativePath(docs, culprit) && rounds <= 7 && pkgs.All(File.Exists) && File.Exists(wasOff)
                && All(docs).SequenceEqual(allH) && ModAddBreakTests.Twice(docs) == "",
                "hunt: 64 mods (one read-only) found in 6 rounds; every mod back as it was, the off one still off");
            ModHunt.Forget();

            // a mod held at Stop: Stop says so and keeps the record; again once let go, every mod is back and the hunt ends
            var st2 = ModHunt.Start(List(), docs);
            var heldOff = Path.Combine(off, Path.GetRelativePath(mods, Path.Combine(docs, st2.Off[0])));
            var stopHeld = Held(heldOff, () => ModHunt.Stop(List(), docs));
            var keptRecord = ModHunt.Current() is not null;
            ModHunt.Stop(List(), docs);
            check(stopHeld && keptRecord && ModHunt.Current() is null && pkgs.All(File.Exists) && All(docs).SequenceEqual(allH),
                "hunt: Stop with a mod held says so and keeps the record; again once let go, every mod is back");

            // a launcher closed halfway through a round (some mods of the off half still on): the answer is not taken, the
            // round is set up again, Stop puts every mod back
            var st3 = ModHunt.Start(List(), docs);
            foreach (var rel in st3.Off.Take(st3.Off.Count / 2))
                File.Move(Path.Combine(off, Path.GetRelativePath("Mods", rel)), Path.Combine(docs, rel));
            var again = Throws<SetupException>(() => ModHunt.Answer(true, List(), docs));
            var redone = st3.Off.All(rel => !File.Exists(Path.Combine(docs, rel)));
            ModHunt.Stop(List(), docs);
            check(again && redone && pkgs.All(File.Exists) && All(docs).SequenceEqual(allH) && ModAddBreakTests.Twice(docs) == "",
                "hunt: a round left halfway is set up again before an answer is taken; Stop puts every mod back");

            // a suspect deleted by the player during the hunt: the hunt still answers and stops, the others back as they were
            var st4 = ModHunt.Start(List(), docs);
            var gone = Path.Combine(docs, st4.Suspects[^1]);
            File.SetAttributes(gone, FileAttributes.Normal);
            File.Delete(gone);
            ModHunt.Answer(false, List(), docs);
            ModHunt.Stop(List(), docs);
            check(ModHunt.Current() is null && pkgs.Where(p => p != gone).All(File.Exists) && File.Exists(wasOff) && ModAddBreakTests.Twice(docs) == "",
                "hunt: a suspect deleted during the hunt does not stop it; Stop puts every other mod back");
            Clear();

            // two versions of a mod and one mod under two names, all on before the hunt: each is a suspect to the end, and on again after it
            foreach (var (n, i) in new[] { ("Hair", 1), ("Hair (2)", 2), ("Copy", 2), ("x1", 3), ("x2", 4), ("x3", 5) }) Put($@"Packages\{n}.package", Pkg(i < 3 ? 900 : (ulong)(900 + i), $"hair {i}"));
            var onBefore = List().Count(m => m.Enabled);
            var st6 = ModHunt.Start(List(), docs);
            var seen = st6.Suspects.Count;
            while (ModHunt.Found(st6) is null) { var lost = !File.Exists(Path.Combine(mods, @"Packages\Hair (2).package")); st6 = ModHunt.Answer(!lost, List(), docs)!; }
            ModHunt.Stop(List(), docs);
            check(seen == 6 && ModHunt.Found(st6) == @"Mods\Packages\Hair (2).package" && List().Count(m => m.Enabled) == onBefore,
                $"hunt: two versions of a mod on together stay suspects and are both on again after it ({ModHunt.Found(st6)}; {List().Count(m => m.Enabled)} of {onBefore} on)");
            Clear();

            // the same beside a file the launcher installed, which no hunt moves
            Put(@"Packages\Ours.package", Pkg(950, "ours one"));
            foreach (var n in new[] { "Ours (2)", "y1", "y2", "y3" }) Put($@"Packages\{n}.package", Pkg(n[0] == 'O' ? 950u : 950u + (ulong)(n[1] - '0'), $"ours {n}"));
            List<ModFile> Ours() => List().Select(m => m with { Locked = m.Name == "Ours.package" }).ToList();
            var st7 = ModHunt.Start(Ours(), docs);
            seen = st7.Suspects.Count;
            while (ModHunt.Found(st7) is null) { var lost = !File.Exists(Path.Combine(mods, @"Packages\Ours (2).package")); st7 = ModHunt.Answer(!lost, Ours(), docs)!; }
            ModHunt.Stop(Ours(), docs);
            check(seen == 4 && ModHunt.Found(st7) == @"Mods\Packages\Ours (2).package" && List().Count(m => m.Enabled) == 5,
                $"hunt: a version of a file the launcher installed, on beside it before, stays a suspect and is on again after it ({ModHunt.Found(st7)}; {List().Count(m => m.Enabled)} of 5 on)");
            Clear();

            // an on and an off mod whose names differ only in case are one place: the hunt leaves both alone
            var cOn = Put(@"Packages\Pair.package", Pkg(200, "on"));
            var cOff = Put(@"Packages\pair.package", Pkg(201, "off"), on: false);
            Put(@"Packages\x1.package", Pkg(202, "x1"));
            Put(@"Packages\x2.package", Pkg(203, "x2"));
            var st5 = ModHunt.Start(List(), docs);
            ModHunt.Stop(List(), docs);
            check(!st5.Before.ContainsKey(@"Mods\Packages\pair.package") && File.Exists(cOn) && File.Exists(cOff) && ModHunt.Current() is null,
                "hunt: an on and an off mod named alike in other case are left alone");
            Clear();

            // ---------- load order and priority ----------

            var lo = new[] { "a", "b", "c" }.Select(n => Put($@"Overrides\{n}.package", Pkg((ulong)n[0], n))).ToList();
            Put(@"ApexLoadOrder\Overrides\001 c.package", Pkg(300, "stale"), on: false); // (an off file under a name the order will use)
            var allL = All(docs);
            List<(ModFile, int)> Order(params int[] ix) => ix.Select(i => (At(lo[i]), 2)).ToList(); // (section 2: Overrides/*.package)
            var u = ModLoadOrder.Apply(docs, Order(2, 0, 1))!;
            var names = Directory.GetFiles(Path.Combine(mods, "ApexLoadOrder", "Overrides")).Where(f => !f.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase)).Select(Path.GetFileName).Order().ToList(); // (an antivirus's own .tmp, for a moment)
            check(names.Count == 3 && names.All(n => n!.EndsWith(".package")) && All(docs).SequenceEqual(allL) && ModAddBreakTests.Twice(docs) == "",
                $"load order: an off file under a name the order wants is never overwritten nor loaded ({string.Join(", ", names)})");
            // a mod turned off by the player since: Undo fails as a whole and loses nothing
            var moved = List().Where(m => m.Enabled && m.Rel.Contains("ApexLoadOrder")).OrderBy(m => m.Name).ToList();
            Mods.SetEnabled(moved[1], false, docs);
            var undoFailed = Throws<SetupException>(() => ModLoadOrder.Back(docs, u));
            check(undoFailed && All(docs).SequenceEqual(allL) && ModAddBreakTests.Twice(docs) == "", "load order: Undo after a mod was turned off fails and loses nothing");
            Clear();
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), Cfg);

            // a mod dropped into another section where a turned-off mod has its name: never two files at one place
            var lo2 = new[] { @"Overrides\a.package", @"Overrides\b.package", @"Packages\c.package" }.Select((r, i) => Put(r, Pkg((ulong)(500 + i), r))).ToList();
            Put(@"Overrides\c.package", Pkg(510, "off c"), on: false);
            var allL2 = All(docs);
            Exception? loErr = null;
            try { ModLoadOrder.Apply(docs, [(At(lo2[0]), 2), (At(lo2[1]), 2), (At(lo2[2]), 2)]); } catch (Exception e) { loErr = e; }
            var cNow = List().Where(m => m.Enabled && File.ReadAllText(m.Path).Contains(@"Packages\c")).ToList();
            check(loErr is null && cNow is [{ } cMod] && cMod.Rel.Contains("Overrides") && All(docs).SequenceEqual(allL2) && ModAddBreakTests.Twice(docs) == ""
                && List().GroupBy(m => m.Rel, StringComparer.OrdinalIgnoreCase).All(g => g.Count() == 1),
                $"load order: a mod moved where a turned-off mod has its name goes there under a free name ({loErr?.Message})");
            Clear();

            // priority: the second move held, the first is put back
            var p1 = Put(@"Packages\first.package", Pkg(400, "first"));
            var p2 = Put(@"Overrides\other.package", Pkg(400, "other"));
            var allP = All(docs);
            var moves = ModPriority.Moves(docs, At(p1), [At(p2)]);
            var pHeld = moves is { Count: 2 } && Held(p2, () => ModPriority.Apply(docs, moves));
            check(pHeld && File.Exists(p1) && File.Exists(p2) && All(docs).SequenceEqual(allP),
                "priority: the second of two moves held: the first is put back, nothing lost");
            Clear();

            // ---------- duplicate assembly ----------

            var asm = ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 1ul, ModConflicts.S3saWrap(ModConflictsTests.Asm("TwiceMod", Guid.NewGuid(), [])))]);
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), "Priority 500\nPackedFile Packages/*.package # mods\nPackedFile Packages/*/*.package # subfolders\n");
            Put(@"Packages\twice.package", asm);
            Put(@"Packages\Sub\twice copy.package", asm);
            Put(@"Packages\broken.package", Encoding.ASCII.GetBytes("DBPF\u0002broken"));
            Put(@"Packages\zero.package", []);
            var sameFound = ModChecks.Run(List(), game, docs).Where(f => DuplicateAssembly.Is(f.Finding.Text)).ToList();
            // (a second later: the same size within one clock tick of Windows would be the same file to the launcher)
            File.SetLastWriteTimeUtc(Put(@"Packages\Sub\twice copy.package", ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 1ul, ModConflicts.S3saWrap(ModConflictsTests.Asm("TwiceMod", Guid.NewGuid(), [])))])), DateTime.UtcNow.AddSeconds(1));
            var dupFound = ModChecks.Run(List(), game, docs).Where(f => DuplicateAssembly.Is(f.Finding.Text)).ToList();
            check(sameFound.Count == 0 && dupFound is [{ Files.Count: 2 }],
                "duplicate assembly: two loaded builds are named under Resource.cfg lines with comments, beside empty and damaged packages; two identical copies are not");
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), Cfg);
            Clear();

            // ---------- conflict scan ----------

            // damaged packages of every kind, one held open by another program: the scan ends, names them, reads the rest
            // the same way every time and lets go of every file
            var rng = new Random(7);
            var good = ModConflicts.WritePackage(Enumerable.Range(0, 12).Select(i => (ModConflicts.TypeXml, 0u, (ulong)i, Encoding.UTF8.GetBytes($"<x{i}/>"))).ToList());
            for (var i = 0; i < 80; i++)
            {
                var b = (byte[])good.Clone();
                for (var k = 0; k < 1 + i % 6; k++) b[rng.Next(i % 2 == 0 ? 96 : 0, b.Length)] = (byte)rng.Next(256);
                Put($@"Packages\fuzz{i:00}.package", i % 9 == 0 ? b[..rng.Next(b.Length)] : b);
            }
            Put(@"Packages\zero.package", []);
            Put(@"Packages\text.package", Encoding.ASCII.GetBytes("hello"));
            Put(@"Packages\ok1.package", good);
            Put(@"Packages\Sub\ok2.package", good);
            var locked = Put(@"Packages\locked.package", good);
            ModConflicts.Report? r1 = null, r2 = null;
            Exception? scanError = null;
            using (File.Open(locked, FileMode.Open, FileAccess.Read, FileShare.None))
                try { r1 = ModConflicts.Scan(new() { Roots = { mods }, LoadedOnly = true }); r2 = ModConflicts.Scan(new() { Roots = { mods }, LoadedOnly = true }); }
                catch (Exception e) { scanError = e; }
            var unknown = r1?.Unknown.Select(n => n.Party).ToList() ?? [];
            check(scanError is null && r1 is not null && ModConflicts.Render(r1) == ModConflicts.Render(r2!) && unknown.Any(f => f.Contains("locked")) && unknown.Any(f => f.Contains("text")),
                $"conflict scan: damaged, empty and held packages end in a report, the same every time, the unreadable ones named ({scanError?.GetType().Name} {scanError?.Message})");
            Clear();
            check(!Directory.EnumerateFiles(mods, "*.package", SearchOption.AllDirectories).Any(), "conflict scan: lets go of every package, damaged ones too");

            // a copy held by another program during the check: not kept as the answer, so the next check reads it and names
            // the mod loaded twice
            Put(@"Packages\dupe.package", good);
            var dupeHeld = Put(@"Packages\Sub\dupe.package", good);
            List<ConflictEntry> Dupes() { var cc = new ConflictCheck { Offline = true }; cc.Check(List(), game, docs); return cc.Last?.Conflicts.Where(c => c.Kind == "duplicate").ToList() ?? []; }
            List<ConflictEntry> whileHeld;
            using (File.Open(dupeHeld, FileMode.Open, FileAccess.Read, FileShare.None)) whileHeld = Dupes();
            check(whileHeld.Count == 0 && Dupes().Count == 1, "conflict check: a mod held during a check is read at the next one, and its second copy named");
            Clear();
        }
        finally
        {
            Fs.RetryDelay = oldDelay;
            ModHunt.Forget();
            Paths.LocalAppData = oldLocal;
            ModNotes.Reload();
            ModProfiles.Reload();
            try { Directory.Delete(root, true); } catch (Exception) { }
        }
    }
}
