// Tries to break adding mods and profile switches (ApexSetup.Core/ModAdd.cs, ModProfiles.cs): a replace that fails in the
// middle, several copies, Keep both, names in other case, the same and other bytes, locked, empty and damaged files,
// Sims3Packs and DCCache, archive tiers, many files, and a switch stopped at every step then finished or undone. After
// each one no mod loads twice, none is lost, and none is left off without the result saying so. In temporary folders only.
using System.IO.Compression;
using System.Text;
using ApexSetup;

static class ModAddBreakTests
{
    const uint Xml = 0x0333406C;
    const string Cfg = "Priority 500\nPackedFile Packages/*.package\nPackedFile Packages/*/*.package\nPriority 1000\nPackedFile Overrides/*.package\nPackedFile Overrides/*/*.package\n";

    // the packages the game loads that hold one resource twice (the list of names and the store receipt are not content)
    internal static string Twice(string docs)
    {
        var seen = new Dictionary<(uint, uint, ulong), string>();
        var bad = new List<string>();
        foreach (var p in ModMerge.LoadedPackages(docs).Order(StringComparer.OrdinalIgnoreCase))
            foreach (var k in Dbpf.Index(p).Where(e => e.Type is not (ModKinds.Nmap or ModKinds.Manifest)).Select(e => (e.Type, e.Group, e.Instance)).Distinct())
                if (!seen.TryAdd(k, p)) bad.Add(Path.GetRelativePath(docs, seen[k]) + " + " + Path.GetRelativePath(docs, p));
        return string.Join("; ", bad.Distinct());
    }

    static byte[] Pkg(ulong key, string text) => ModAddTests.Pkg((Xml, key, text));
    static string Text(string path) => Encoding.ASCII.GetString(File.ReadAllBytes(path));
    static bool Throws<T>(Action a) where T : Exception { try { a(); return false; } catch (T) { return true; } }

    public static void Run(Action<bool, string> check)
    {
        var root = Path.Combine(Path.GetTempPath(), "apex-addbreak-" + Guid.NewGuid().ToString("N"));
        var (oldLocal, oldRecycle, oldDelay, oldRunning, oldFail) = (Paths.LocalAppData, ModMerge.Recycle, Fs.RetryDelay, Games.IsRunning, ModProfiles.FailPoint);
        try
        {
            Paths.LocalAppData = Path.Combine(root, "Local");
            ModNotes.Reload();
            ModProfiles.Reload();
            Fs.RetryDelay = TimeSpan.FromMilliseconds(1);
            var recycled = Path.Combine(root, "Recycle");
            Directory.CreateDirectory(recycled);
            Action<string> toBin = p => File.Move(p, Path.Combine(recycled, Path.GetFileName(p) + "." + Guid.NewGuid().ToString("N")));
            ModMerge.Recycle = toBin;
            bool InBin(string text) => Directory.GetFiles(recycled).Any(f => Text(f).Contains(text));
            var docs = Path.Combine(root, "Docs");
            var mods = Path.Combine(docs, "Mods");
            var bin = Path.Combine(root, "Game", "Game", "Bin");
            Directory.CreateDirectory(bin);
            var game = new Game(Path.Combine(root, "Game"), bin, "TS3W.exe", Edition.Steam, "1.67.2");
            Directory.CreateDirectory(Path.Combine(mods, "Packages"));
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), Cfg);
            var off = Mods.Disabled(docs);
            var drop = Path.Combine(root, "drop");
            string Put(string rel, byte[] data, bool on = true) { var p = Path.Combine(on ? mods : off, rel); Directory.CreateDirectory(Path.GetDirectoryName(p)!); File.WriteAllBytes(p, data); return p; }
            string Drop(string name, byte[] data) { var p = Path.Combine(drop, name); Directory.CreateDirectory(Path.GetDirectoryName(p)!); File.WriteAllBytes(p, data); return p; }
            string Zip(string name, params (string Entry, byte[] Data)[] files)
            {
                Directory.CreateDirectory(drop);
                var p = Path.Combine(drop, name);
                using var z = ZipFile.Open(p, ZipArchiveMode.Create);
                foreach (var (entry, data) in files) using (var s = z.CreateEntry(entry).Open()) s.Write(data);
                return p;
            }
            List<ModFile> List() => Mods.List(game, docs, kinds: false);
            ModAdd Open(params string[] paths) => ModAdd.Open(game, docs, "Packages", paths, List());
            List<ModFile> Named(string name) => List().Where(m => Path.GetFileNameWithoutExtension(m.Name).StartsWith(name, StringComparison.OrdinalIgnoreCase)).ToList();
            bool NoParts() => !Directory.EnumerateFiles(root, "*.apex-part", SearchOption.AllDirectories).Any();
            bool OneRel() => List().GroupBy(m => m.Rel, StringComparer.OrdinalIgnoreCase).All(g => g.Count() == 1);

            // ---------- adding ----------

            // accented names in a zip: marked as UTF-8, UTF-8 without the mark, and in the PC's own code page (Windows' own zips)
            var oem = CodePagesEncodingProvider.Instance.GetEncoding(System.Globalization.CultureInfo.CurrentCulture.TextInfo.OEMCodePage);
            if (oem is not null && oem.GetString(oem.GetBytes("é ü")) == "é ü")
                foreach (var (how, enc) in new (string, Encoding?)[] { ("marked", null), ("UTF-8", new UTF8Encoding(false)), ("code page", oem) })
                {
                    Directory.CreateDirectory(drop);
                    var p = Path.Combine(drop, how + ".zip");
                    using (var z = ZipFile.Open(p, ZipArchiveMode.Create, enc)) foreach (var n in new[] { "café.package", "cafü.package" }) using (var s = z.CreateEntry(n).Open()) s.Write(Pkg(900UL + n[3], n[..3]));
                    using var add = Open(p);
                    check(add.Items.Select(i => i.Name).SequenceEqual(["café.package", "cafü.package"]), $"add: accented names in a zip are kept ({how}: {string.Join(", ", add.Items.Select(i => i.Name))})");
                }

            // a zip whose list of files is damaged is said so and let go: it can be deleted while the window shows it
            var torn = Path.Combine(drop, "torn.zip");
            Directory.CreateDirectory(drop);
            using (var z = ZipFile.Open(torn, ZipArchiveMode.Create)) { using var s = z.CreateEntry("one.package").Open(); s.Write(Pkg(910, "one")); }
            var cut = File.ReadAllBytes(torn);
            cut[cut.AsSpan().IndexOf("PK\x01\x02"u8) + 2] = 9;
            File.WriteAllBytes(torn, cut);
            using (var add = Open(torn))
            {
                var stuck = Throws<IOException>(() => { using var f = new FileStream(torn, FileMode.Open, FileAccess.ReadWrite, FileShare.None); });
                check(add.Items.Single().Problem is not null && !stuck, $"add: a damaged zip is said so and not kept open ({add.Items[0].Problem}; {(stuck ? "held" : "free")})");
            }
            File.Delete(torn);

            // installed three times (two the same bytes, one an older build under a name in other case) and once turned off:
            // Replace leaves one copy on, the new one; the others go to the Recycle Bin, the one turned off stays off
            Put(Path.Combine("Packages", "T1", "hair.package"), Pkg(1, "hair old"));
            Put(Path.Combine("Packages", "T2", "hair.package"), Pkg(1, "hair old"));
            Put(Path.Combine("Packages", "T3", "HAIR.package"), Pkg(1, "hair older"));
            Put(Path.Combine("Packages", "hair.package"), Pkg(1, "hair off"), on: false);
            using (var add = Open(Drop("hair.package", Pkg(1, "hair new"))))
            {
                var i = add.Items.Single();
                add.Add(i);
                check(i is { Replace: true, Copies.Count: 2 } && Twice(docs) == "" && Named("hair").Where(m => m.Enabled).ToList() is [{ } on] && Text(on.Path).Contains("hair new")
                      && Named("hair").Single(m => !m.Enabled) is { } offHair && Text(offHair.Path).Contains("hair off") && InBin("hair old") && InBin("hair older") && NoParts() && OneRel(),
                    "add break: Replace of a mod installed three times leaves one copy on, the others in the Recycle Bin, the one turned off off | " + Twice(docs));
            }

            // a folder is taken at every depth, and a link in it is not followed (told by its target: OneDrive's own files
            // and folders have the attribute of a link and none)
            Drop(Path.Combine("deep", "one.package"), Pkg(300, "one"));
            Drop(Path.Combine("deep", "In", "In", "two.package"), Pkg(301, "two"));
            Drop(Path.Combine("far", "three.package"), Pkg(302, "three"));
            var link = Path.Combine(drop, "deep", "Link");
            using (var mk = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", $"/c mklink /J \"{link}\" \"{Path.Combine(drop, "far")}\"") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true })!) mk.WaitForExit();
            var linked = File.Exists(Path.Combine(link, "three.package"));
            using (var add = Open(Path.Combine(drop, "deep")))
                check(add.Items.Select(i => i.Name).Order().SequenceEqual(["one.package", "two.package"]) && Saves.Under(Path.Combine(drop, "deep"), folders: true).Count() == 2,
                    $"add: a folder is taken at every depth, a link in it is not followed ({(linked ? "with a link" : "no link could be made here")}: {string.Join(", ", add.Items.Select(i => i.Name))})");
            if (linked) Directory.Delete(link); // (the link only)

            // the old version can't go to the Recycle Bin after its copies did: the old one stays on, once, and nothing is half added
            var capeOld = Put(Path.Combine("Packages", "C1", "cape.package"), Pkg(2, "cape old"));
            Put(Path.Combine("Packages", "C2", "cape.package"), Pkg(2, "cape old"));
            using (var add = Open(Drop("cape.package", Pkg(2, "cape new"))))
            {
                var i = add.Items.Single();
                ModMerge.Recycle = p => { if (p.Equals(capeOld, StringComparison.OrdinalIgnoreCase)) throw new SetupException("Windows couldn't move the file to the Recycle Bin."); toBin(p); };
                var threw = Throws<SetupException>(() => add.Add(i));
                ModMerge.Recycle = toBin;
                check(threw && i.Added is null && Twice(docs) == "" && Named("cape") is [{ Enabled: true } c] && Text(c.Path).Contains("cape old") && NoParts(),
                    "add break: an old version that can't go to the Recycle Bin stays on once, and the new one is not added | " + Twice(docs));
            }

            // the new file can't take the old one's place once the old one is in the Recycle Bin: the player is told, and
            // nothing loads twice or is left half written
            using (var add = Open(Drop("cape.package", Pkg(2, "cape newer"))))
            {
                var i = add.Items.Single();
                ModMerge.Recycle = p => { toBin(p); Directory.CreateDirectory(p); };
                var why = "";
                try { add.Add(i); } catch (SetupException e) { why = e.Message; }
                ModMerge.Recycle = toBin;
                Directory.Delete(capeOld);
                check(why.Contains("Recycle Bin") && i.Added is null && Twice(docs) == "" && InBin("cape old") && NoParts(),
                    "add break: a new version that can't take the old one's place says the old one is in the Recycle Bin | " + why);
            }

            // Keep both of a version whose name differs only in case: it goes in turned off, under a name of its own
            Put(Path.Combine("Packages", "Belt.package"), Pkg(3, "belt a"));
            using (var add = Open(Drop("BELT.package", Pkg(3, "belt b"))))
            {
                var i = add.Items.Single();
                i.Replace = false;
                add.Add(i);
                var m = List().Single(x => x.Path == i.Added);
                var refused = Throws<SetupException>(() => Mods.SetEnabled(m, true, docs, ModMerge.LoadedPackages(docs)));
                check(i is { Shares: true } && !m.Enabled && Twice(docs) == "" && OneRel() && refused && Named("belt").Count(x => x.Enabled) == 1,
                    "add break: Keep both of a version named in other case goes in turned off, and can't be turned on beside the other | " + i.Added);
            }

            // two versions of one mod in one archive, both ticked: the second goes in turned off
            using (var add = Open(Zip("caps.zip", ("a/Cap.package", Pkg(4, "cap 1")), ("b/Cap.package", Pkg(4, "cap 2")))))
            {
                add.Items[1].Add = true;
                foreach (var i in add.Items) add.Add(i);
                check(add.Items[1].OtherInList && add.Items.All(i => i.Added is not null) && Twice(docs) == "" && Named("cap").Count(m => m.Enabled) == 1 && OneRel(),
                    "add break: two versions of one mod in a list, both ticked, never load together | " + Twice(docs));
            }

            // the same bytes under another name, installed and turned off: told so, and never added a second time
            var boots = Put(Path.Combine("Packages", "Boots.package"), Pkg(5, "boots"), on: false);
            using (var add = Open(Drop("Boots_copy.package", Pkg(5, "boots"))))
            {
                var i = add.Items.Single();
                check(i is { SameAs: "Boots.package", OtherMod.Enabled: false, Add: false } && Throws<InvalidOperationException>(() => add.Add(i)) && File.Exists(boots) && Named("boots").Count == 1,
                    "add break: the same bytes turned off under another name are told, and not added again");
            }

            // empty, damaged and cut packages in a folder: each is told, the rest go in
            var good = Pkg(6, "good one");
            Drop(Path.Combine("mixed", "empty.package"), []);
            Drop(Path.Combine("mixed", "junk.package"), Enumerable.Range(0, 300).Select(n => (byte)(n * 7)).ToArray());
            Drop(Path.Combine("mixed", "torn.package"), Pkg(7, "torn one")[..100]);
            Drop(Path.Combine("mixed", "good.package"), good);
            using (var add = Open(Path.Combine(drop, "mixed")))
            {
                foreach (var i in add.Items.Where(i => i.Ok && i.Add)) add.Add(i);
                string P(string n) => add.Items.Single(i => i.Name == n) is var i && i.Added is not null ? "added" : i.Problem ?? i.Warning ?? "?";
                check(P("good.package") == "added" && P("empty.package") == "The file is empty." && P("junk.package") != "added" && P("torn.package") != "added" && Twice(docs) == "" && NoParts(),
                    "add break: an empty, a damaged and a cut package are told, the good one goes in | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + P(i.Name))));
            }

            // a file held open by another program while it is added: refused, nothing left behind
            var held = Drop("held.package", Pkg(8, "held"));
            using (var add = Open(held))
            {
                bool threw;
                using (File.Open(held, FileMode.Open, FileAccess.Read, FileShare.None)) threw = Throws<IOException>(() => add.Add(add.Items.Single()));
                check(threw && add.Items.Single().Added is null && Named("held").Count == 0 && NoParts(), "add break: a file held open by another program is not added, and nothing is left");
            }

            // a Sims3Pack whose two items share a title: both go in under their own names; given again, both are told; an item
            // that is a new version of one installed replaces it; a damaged DCCache file takes nothing for installed
            byte[] Item(ulong key, string text) => ModAddTests.Pkg((Xml, key, text), (ModKinds.Manifest, key, "<?xml version=\"1.0\"?><manifest><PackageTitle>Dress</PackageTitle></manifest>"));
            var dress = Drop("Dress.Sims3Pack", ModAddTests.Sims3PackOf("Dresses", ("0x1.package", "caspart", Item(9, "dress 1")), ("0x2.package", "caspart", Item(10, "dress 2"))));
            using (var add = Open(dress))
            {
                foreach (var i in add.Items.Where(i => i.Ok && i.Add)) add.Add(i);
                check(add.Items.Select(i => i.Name).Order().SequenceEqual(["Dress (2).package", "Dress.package"]) && add.Items.All(i => i.Added is not null) && Twice(docs) == "",
                    "add break: two Sims3Pack items of one title go in under two names | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + (i.Problem ?? i.Added))));
            }
            Directory.CreateDirectory(Path.Combine(docs, "DCCache"));
            File.WriteAllBytes(Path.Combine(docs, "DCCache", "dcdb0.dbc"), [1, 2, 3, 4]);
            using (var add = Open(dress))
                check(add.Items.All(i => i is { SameAs: not null, InStore: false, Add: false }), "add break: a Sims3Pack given again is told, a damaged DCCache file changes nothing");
            var dress2 = Drop("Dress2.Sims3Pack", ModAddTests.Sims3PackOf("Dresses", ("0x1.package", "caspart", Item(9, "dress 1 fixed"))));
            using (var add = Open(dress2))
            {
                var i = add.Items.Single();
                add.Add(i);
                check(i is { Replace: true } && Twice(docs) == "" && Named("dress").Count(m => m.Enabled) == 2 && InBin("dress 1"), "add break: a Sims3Pack item that updates an installed one replaces it");
            }

            // a mod packed for Overrides that is installed in Packages: replaced there, or kept turned off in Overrides
            Put(Path.Combine("Packages", "Fix.package"), Pkg(11, "fix 1"));
            using (var add = Open(Zip("fix.zip", ("Mods/Overrides/Fix.package", Pkg(11, "fix 2")))))
            {
                var i = add.Items.Single();
                add.Add(i);
                check(i is { Tier: "Overrides", Replace: true } && i.Added == Path.Combine(mods, "Packages", "Fix.package") && Twice(docs) == "" && !Directory.Exists(Path.Combine(mods, "Overrides")),
                    "add break: a mod packed for another tier replaces its installed version where it is | " + i.Added);
            }
            using (var add = Open(Zip("fix3.zip", ("Mods/Overrides/Fix.package", Pkg(11, "fix 3")))))
            {
                var i = add.Items.Single();
                i.Replace = false;
                add.Add(i);
                check(i.Added!.StartsWith(Path.Combine(off, "Overrides") + Path.DirectorySeparatorChar) && Twice(docs) == "" && OneRel(), "add break: Keep both of it goes in turned off under its tier | " + i.Added);
            }

            // many files at once: 300 mods, two the same bytes under two names and a second version of one in a subfolder
            var many = Path.Combine(drop, "many");
            for (var k = 0; k < 300; k++) Drop(Path.Combine("many", $"m{k:000}.package"), Pkg(1000UL + (ulong)k, $"many {k}"));
            Drop(Path.Combine("many", "m000 copy.package"), Pkg(1000, "many 0"));
            Drop(Path.Combine("many", "sub", "m001.package"), Pkg(1001, "many 1 b"));
            using (var add = Open(many))
            {
                foreach (var i in add.Items.Where(i => i.Ok && i.Add)) add.Add(i);
                check(add.Items.Count(i => i.Added is not null) == 300 && add.Items.Count(i => i.SameInList) == 1 && Twice(docs) == "" && NoParts() && OneRel(),
                    "add break: 300 mods with a copy and a second version among them go in once each | " + Twice(docs));
            }

            // ---------- profile switches ----------

            foreach (var f in Directory.GetFiles(mods, "*.package", SearchOption.AllDirectories)) File.Delete(f);
            if (Directory.Exists(off)) Directory.Delete(off, true);
            var names = new[] { "alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf", "hotel" };
            for (var k = 0; k < names.Length; k++) File.WriteAllBytes(Path.Combine(mods, "Packages", names[k] + ".package"), ModToolsTests.Dbpf20(k + 1));
            string On() => string.Join(",", List().Where(m => m.Enabled).Select(m => Path.GetFileNameWithoutExtension(m.Name)).Order());
            ModFile[] As(string on) => [.. List().Select(m => m with { Enabled = on.Split(',').Contains(Path.GetFileNameWithoutExtension(m.Name)) })];
            ModProfile Prof(string name) => ModProfiles.All().Single(p => p.Name == name);
            // a switch the launcher is stopped in at its nth move: that move and the put-back fail, as when it ends
            void Stop(string profile, int at)
            {
                var p = ModProfiles.PlanFor(Prof(profile), List(), docs);
                var calls = 0;
                ModProfiles.FailPoint = _ => { if (++calls == at) { Games.IsRunning = () => true; throw new IOException("stopped"); } };
                try { ModProfiles.Apply(p.TurnOn, p.TurnOff, docs, profile); } catch (Exception e) when (e is SetupException or IOException) { }
                finally { ModProfiles.FailPoint = _ => { }; Games.IsRunning = () => false; }
            }
            List<ModFile> Switch(string profile) { var p = ModProfiles.PlanFor(Prof(profile), List(), docs); return ModProfiles.Apply(p.TurnOn, p.TurnOff, docs, profile); }

            ModProfiles.Create("All", List(), activate: false);
            ModProfiles.Create("Half", As("alpha,bravo,charlie,delta"), activate: false);
            ModProfiles.Create("Swap", As("charlie,delta,echo,foxtrot"), activate: false);

            // a finish that fails (a mod held open) keeps the stopped switch to finish or undo; nothing moved meanwhile
            Stop("Half", 2);
            var half = On();
            bool kept;
            using (File.Open(Path.Combine(mods, "Packages", "golf.package"), FileMode.Open, FileAccess.Read, FileShare.None))
                kept = Throws<IOException>(() => ModProfiles.Resume(true, List(), docs)) && ModProfiles.Pending() is { Profile: "Half" } && On() == half;
            ModProfiles.Resume(true, List(), docs);
            check(kept && On() == "alpha,bravo,charlie,delta" && ModProfiles.Pending() is null && Twice(docs) == "",
                $"profile break: a finish that fails keeps the stopped switch waiting, and it finishes once the file is free ({half})");

            // stopped at every move of a switch that turns mods off and on, then undone or finished: as before, or as the profile
            var bad = new List<string>();
            foreach (var finish in new[] { false, true })
                for (var at = 1; at <= 4; at++)
                {
                    Stop("Swap", at);
                    var waiting = ModProfiles.Pending() is not null;
                    var twice = Twice(docs);
                    if (waiting) ModProfiles.Resume(finish, List(), docs);
                    var want = finish && waiting ? "charlie,delta,echo,foxtrot" : "alpha,bravo,charlie,delta";
                    if (On() != want || twice != "" || ModProfiles.Pending() is not null) bad.Add($"{(finish ? "finish" : "undo")} at {at}: {On()} {twice}");
                    if (On() != "alpha,bravo,charlie,delta") Switch("Half");
                }
            check(bad.Count == 0, "profile break: a switch stopped at each move is finished or undone whole, never loading a mod twice | " + string.Join(" | ", bad));

            // another version of a mod the switch turns on, put on in another folder meanwhile: finishing is refused and
            // the switch waits; undoing it brings every mod back
            Stop("Swap", 3);
            var echoAgain = Path.Combine(mods, "Packages", "Sub", "echo.package");
            Directory.CreateDirectory(Path.GetDirectoryName(echoAgain)!);
            var other = ModToolsTests.Dbpf20(5);
            other[100] ^= 1;
            File.WriteAllBytes(echoAgain, other);
            var refusedFinish = Throws<SetupException>(() => ModProfiles.Resume(true, List(), docs)) && ModProfiles.Pending() is not null && Twice(docs) == "";
            ModProfiles.Resume(false, List(), docs);
            check(refusedFinish && On() == "alpha,bravo,charlie,delta,echo" && ModProfiles.Pending() is null && Twice(docs) == "",
                "profile break: another version put on meanwhile refuses the finish, the switch waits, and undo brings every mod back | " + On());
            File.Delete(echoAgain);

            // the record written in other case still finds its mods
            Stop("Swap", 2);
            var journal = Path.Combine(Paths.Data, "profile-switch.json");
            File.WriteAllText(journal, File.ReadAllText(journal).ToUpperInvariant().Replace("\"PROFILE\"", "\"Profile\"").Replace("\"TURNON\"", "\"TurnOn\"").Replace("\"TURNOFF\"", "\"TurnOff\"").Replace("\"SWAP\"", "\"Swap\"").Replace("\"ACTIVATE\"", "\"Activate\"").Replace("TRUE", "true"));
            ModProfiles.Resume(false, List(), docs);
            check(On() == "alpha,bravo,charlie,delta" && ModProfiles.Pending() is null, "profile break: a record whose places differ in case still puts every mod back | " + On());

            // two copies of one mod (the same bytes) in two folders, both off, both on in the profile: only one goes on
            var twinA = Path.Combine(mods, "Packages", "One", "india.package");
            Directory.CreateDirectory(Path.GetDirectoryName(twinA)!);
            File.WriteAllBytes(twinA, ModToolsTests.Dbpf20(20));
            Directory.CreateDirectory(Path.Combine(mods, "Packages", "Two"));
            File.Copy(twinA, Path.Combine(mods, "Packages", "Two", "india.package"));
            ModProfiles.Create("Twins", List(), activate: false);
            foreach (var m in List().Where(m => m.Name == "india.package")) Mods.SetEnabled(m, false, docs);
            var twinPlan = ModProfiles.PlanFor(Prof("Twins"), List(), docs);
            ModProfiles.Apply(twinPlan.TurnOn, twinPlan.TurnOff, docs);
            check(List().Count(m => m.Name == "india.package" && m.Enabled) == 1 && List().Count(m => m.Name == "india.package") == 2 && Twice(docs) == "",
                "profile break: two copies of one mod a profile has on: one goes on, the other is left off");
            foreach (var m in List().Where(m => m.Name == "india.package")) File.Delete(m.Path);

            // an empty file on and another one off do not stop a switch
            var empty1 = Path.Combine(mods, "Packages", "empty one.package");
            File.WriteAllBytes(empty1, []);
            File.WriteAllBytes(Path.Combine(mods, "Packages", "empty two.package"), []);
            ModProfiles.Create("Empties", List(), activate: false);
            Mods.SetEnabled(List().Single(m => m.Name == "empty two.package"), false, docs);
            Mods.SetEnabled(List().Single(m => m.Name == "alpha.package"), false, docs);
            var emptyOk = !Throws<SetupException>(() => Switch("Empties"));
            check(emptyOk && List().Where(m => m.Name.StartsWith("empty") || m.Name == "alpha.package").All(m => m.Enabled), "profile break: two empty files do not stop a switch");
            foreach (var m in List().Where(m => m.Name.StartsWith("empty"))) File.Delete(m.Path);
            Switch("Half");

            // 200 mods, stopped at the 100th move, then finished; and back
            Directory.CreateDirectory(Path.Combine(mods, "Packages", "Many"));
            for (var k = 0; k < 200; k++) File.WriteAllBytes(Path.Combine(mods, "Packages", "Many", $"many {k:000}.package"), Pkg(5000UL + (ulong)k, $"many {k}"));
            ModProfiles.Create("Many on", List(), activate: false);
            ModProfiles.Create("Many off", [.. List().Select(m => m.Name.StartsWith("many") ? m with { Enabled = false } : m)], activate: false);
            Stop("Many off", 100);
            var stoppedAt = List().Count(m => m.Name.StartsWith("many") && m.Enabled);
            ModProfiles.Resume(true, List(), docs);
            var allOff = List().Count(m => m.Name.StartsWith("many") && !m.Enabled);
            Stop("Many on", 150);
            ModProfiles.Resume(false, List(), docs);
            var stillOff = List().Count(m => m.Name.StartsWith("many") && !m.Enabled);
            Switch("Many on");
            check(stoppedAt == 101 && allOff == 200 && stillOff == 200 && List().Count(m => m.Name.StartsWith("many") && m.Enabled) == 200 && ModProfiles.Pending() is null && Twice(docs) == "",
                $"profile break: 200 mods stopped halfway are finished, undone and switched whole ({stoppedAt}, {allOff}, {stillOff})");
        }
        catch (Exception e) { check(false, "add break threw: " + e); }
        finally
        {
            (Paths.LocalAppData, ModMerge.Recycle, Fs.RetryDelay, Games.IsRunning, ModProfiles.FailPoint) = (oldLocal, oldRecycle, oldDelay, oldRunning, oldFail);
            ModNotes.Reload();
            ModProfiles.Reload();
            try { Directory.Delete(root, true); } catch (Exception) { }
        }
    }
}
