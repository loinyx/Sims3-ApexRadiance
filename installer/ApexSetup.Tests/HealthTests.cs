// Offline checks of the Health analyzers (GameCaches, ScriptErrors, SaveHealth, SessionHistory, PlaceChecks, ConflictCheck)
// on folders made here. APEX_HEALTH_REAL=1 adds a read-only run on the player's real Documents and the game in
// APEX_HEALTH_GAME: it lists, reads and reports, and writes only to the temporary launcher data.
using System.Text;
using ApexSetup;

static class HealthTests
{
    public static void Run(Action<bool, string> check)
    {
        var root = Directory.CreateTempSubdirectory("ApexHealthTest-").FullName;
        var oldLocal = Paths.LocalAppData;
        Paths.LocalAppData = Path.Combine(root, "Local");
        try
        {
            Caches(check, Path.Combine(root, "caches"));
            Errors(check, Path.Combine(root, "errors"));
            SavesCheck(check, Path.Combine(root, "saves"));
            Sessions(check);
            Places(check);
            Conflicts(check, Path.Combine(root, "conflicts"));
            if (Environment.GetEnvironmentVariable("APEX_HEALTH_REAL") == "1") Real();
        }
        catch (Exception e) { check(false, "health: exception " + e); }
        finally
        {
            Games.IsRunning = () => false;
            Paths.LocalAppData = oldLocal;
            try { Directory.Delete(root, true); } catch (Exception) { }
        }
    }

    static void Write(string path, string text)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, text);
    }

    // an empty DBPF 2 package of this many bytes: its index (4 bytes) at the end, where the header says
    static void Package(string path, int bytes)
    {
        var b = new byte[bytes];
        BitConverter.GetBytes(0x46504244u).CopyTo(b, 0); BitConverter.GetBytes(2u).CopyTo(b, 4);
        BitConverter.GetBytes(4u).CopyTo(b, 44); BitConverter.GetBytes((uint)bytes - 4).CopyTo(b, 64);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllBytes(path, b);
    }

    static void Caches(Action<bool, string> check, string docs)
    {
        foreach (var n in new[] { "CASPartCache.package", "scriptCache.package", @"WorldCaches\Riverview_objects.package", @"Thumbnails\CASThumbnails.package", @"FeaturedItems\thumb_1.png" })
            Write(Path.Combine(docs, n), "cache " + n);
        Write(Path.Combine(docs, @"DCCache\dcdb0.dbc"), "installed content");
        Write(Path.Combine(docs, "Options.ini"), "options");
        var list = GameCaches.List(docs);
        check(list.Count == 5 && !list.Any(c => c.Rel.StartsWith("DCCache")), "caches: the five caches are listed, DCCache and Options.ini are not");

        Games.IsRunning = () => true;
        var refused = false;
        try { GameCaches.Clean(docs); } catch (SetupException) { refused = true; }
        Games.IsRunning = () => false;
        check(refused && GameCaches.List(docs).Count == 5 && GameCaches.Backup(docs) is null, "caches: Clean refuses while the game runs and moves nothing");

        var moved = GameCaches.Clean(docs);
        check(moved > 0 && GameCaches.List(docs).Count == 0 && GameCaches.Backup(docs) is not null && File.Exists(Path.Combine(docs, @"DCCache\dcdb0.dbc")),
            "caches: Clean moves them to the launcher's backup and leaves DCCache");
        Write(Path.Combine(docs, "CASPartCache.package"), "rebuilt");
        check(GameCaches.Restore(docs) && File.ReadAllText(Path.Combine(docs, "CASPartCache.package")) == "cache CASPartCache.package"
              && File.Exists(Path.Combine(docs, @"WorldCaches\Riverview_objects.package")) && GameCaches.Backup(docs) is null,
            "caches: Restore puts the originals back over the rebuilt ones");

        string? Offer()
        {
            var log = Engine.Log;
            Engine.Log = _ => { };
            try { return Health.Gather(null!, null!, docs, null).FirstOrDefault(i => i.Finding.Suggest == "Clear the game caches")?.Finding.Text; }
            finally { Engine.Log = log; }
        }
        SessionHistory.Add(new(DateTime.Now, TimeSpan.FromMinutes(5), 3_900L << 20, SessionEnd.LowMemory, -1));
        var afterLow = Offer();
        SessionHistory.Add(new(DateTime.Now.AddSeconds(1), TimeSpan.FromMinutes(5), 1L << 30, SessionEnd.Crash, -1));
        check(afterLow is null && Offer() is not null, $"health: clearing caches is offered after a crash, not after running out of memory ({afterLow})");
        File.Delete(Path.Combine(Paths.Data, "sessions.json"));

        var logged = new List<string>();
        var oldLog = Engine.Log;
        Engine.Log = e => logged.Add(e.GetType().Name + ": " + e.Message);
        GameCaches.Clean(docs);
        SessionHistory.Add(new(DateTime.Now, TimeSpan.FromMinutes(5), 1L << 30, SessionEnd.Crash, -1));
        var keptAfterCrash = GameCaches.Backup(docs) is not null;
        SessionHistory.Add(new(DateTime.Now, TimeSpan.FromMinutes(5), 1L << 30, SessionEnd.Normal, 0), docs);
        Engine.Log = oldLog;
        check(keptAfterCrash && GameCaches.Backup(docs) is null, $"caches: the backup is kept after a crash and dropped after a normal game {(keptAfterCrash ? "" : "(not kept)")} {GameCaches.Backup(docs)} {string.Join(" | ", logged)}");
        File.Delete(Path.Combine(Paths.Data, "sessions.json"));
    }

    // NRaas ErrorTrap's layout (unescaped <...> inside Content, as the real files have it)
    static string ErrorTrap(params string[] frames) =>
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<NRaas.ErrorTrap>\n<ModVersion value=\"100\"/>\n<Content>\n\n-- Script Errors --\n\n Career: <Unemployed>\n\n"
        + "System.NullReferenceException: A null value was found where an object instance was required.\n"
        + string.Join("\n", frames.Select((f, i) => $"#{i}: 0x0001d callvirt   in {f} () ()")) + "\n\n</Content>\n</NRaas.ErrorTrap>\n";

    static void Errors(Action<bool, string> check, string docs)
    {
        // a script mod whose assembly defines Fixture.Entry
        var pkg = Path.Combine(docs, @"Mods\Packages\fixturemod.package");
        Directory.CreateDirectory(Path.GetDirectoryName(pkg)!);
        File.WriteAllBytes(pkg, ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 1ul, ModConflicts.S3saWrap(ModConflictsTests.Asm("FixtureMod", Guid.NewGuid(), [])))]));
        var mods = new List<ModFile> { new(pkg, @"Mods\Packages\fixturemod.package", new FileInfo(pkg).Length, ModKind.Script, true, false),
            new(Path.Combine(docs, @"Mods\Packages\SomeMod\SomeMod_Script.package"), @"Mods\Packages\SomeMod\SomeMod_Script.package", 1, ModKind.Script, true, false) };

        Write(Path.Combine(docs, "ScriptError_PC__a.xml"), ErrorTrap("Sims3.Gameplay.Core.Sims3.Gameplay.Core.Lot:Get", "Fixture.Fixture.Entry:Init", "ScriptCore.ScriptCore.ScriptProxy:Simulate"));
        Write(Path.Combine(docs, "ScriptError_PC__b.xml"), ErrorTrap("Sims3.Gameplay.Actors.Sims3.Gameplay.Actors.Sim:DoRoute") + "\n<broken <<< not xml");
        Write(Path.Combine(docs, "SomeMod_Error_2030-01-01_1__x.xml"), "<SomeMod><Line>ERROR\nSystem.InvalidCastException: bad\n#0: 0x0 call in SomeMod.SomeMod.Boot:Run () ()\n</Line></SomeMod>");
        Write(Path.Combine(docs, "xcpt PC 30-01-01 10.00.00.txt"), "[Exception info]\ntype: ACCESS_VIOLATION reading\naddress: 0x7a1ff912 \"X:\\Game\\Bin\\Crashy.asi\":0x0001\n\n[Call stack]\nX:\\Game\\Bin\\TS3W.exe\n0x1\n");
        Write(Path.Combine(docs, "ScriptError_PC__old.xml"), ErrorTrap("Fixture.Fixture.Entry:Init"));
        File.SetLastWriteTime(Path.Combine(docs, "ScriptError_PC__old.xml"), DateTime.Now.AddDays(-30));
        // a huge log: one error at the top, then 6 MB of noise past MaxBytes
        var huge = new StringBuilder(ErrorTrap("Fixture.Fixture.Entry:Init"));
        huge.Append('x', 6 << 20);
        Write(Path.Combine(docs, "ScriptError_PC__huge.xml"), huge.ToString());
        Write(Path.Combine(docs, "ScriptError_PC__empty.xml"), "");
        // a mod since removed: its old logs no longer count
        Write(Path.Combine(docs, "GoneMod_Error_2030-01-01_1__x.xml"), "<GoneMod><Line>ERROR\nSystem.InvalidCastException: bad\n#0: 0x0 call in GoneMod.GoneMod.Boot:Run () ()\n</Line></GoneMod>");

        // an add-on script mod without its base mod (Mono's and the game's assemblies are always there)
        ModFile Script(string name, string[] refs)
        {
            var p = Path.Combine(docs, @"Mods\Packages", name + ".package");
            File.WriteAllBytes(p, ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 1ul, ModConflicts.S3saWrap(ModConflictsTests.Asm(name, Guid.NewGuid(), [], refs: refs)))]));
            return new(p, @"Mods\Packages\" + name + ".package", new FileInfo(p).Length, ModKind.Script, true, false);
        }
        var addon = Script("AddOnMod", ["BaseMod", "System.Xml", "ScriptCore"]);
        var lost = new MissingAssembly().Check([mods[0], addon], null!, docs).ToList();
        var baseMod = Script("BaseMod", []);
        check(lost.Count == 1 && lost[0].Finding.Args.SequenceEqual(["AddOnMod.package", "BaseMod"]) && lost[0].Files.Single() == addon.Path
              && !new MissingAssembly().Check([addon, baseMod], null!, docs).Any() && new MissingAssembly().Check([addon, baseMod with { Enabled = false }], null!, docs).Count() == 1,
            "mod checks: an add-on whose base assembly is missing or switched off is named; with its base mod installed it is not");
        // a package with two assemblies that both need the missing one: named once
        var twoPath = Path.Combine(docs, @"Mods\Packages", "TwoAsm.package");
        File.WriteAllBytes(twoPath, ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 1ul, ModConflicts.S3saWrap(ModConflictsTests.Asm("TwoA", Guid.NewGuid(), [], refs: ["BaseMod"]))),
            (ModConflicts.TypeS3sa, 0u, 2ul, ModConflicts.S3saWrap(ModConflictsTests.Asm("TwoB", Guid.NewGuid(), [], refs: ["BaseMod", "OtherBase"])))]));
        var two = new ModFile(twoPath, @"Mods\Packages\TwoAsm.package", new FileInfo(twoPath).Length, ModKind.Script, true, false);
        var twoLost = new MissingAssembly().Check([two], null!, docs).ToList();
        check(twoLost.Count == 1 && twoLost[0].Finding.Args[1] == "BaseMod, OtherBase", "mod checks: a package with several assemblies is named once, with everything it misses");
        // one script assembly in two packages that are on: the same bytes are one copy, under the same key or another
        var again = Script("BaseModCopy", []);
        File.WriteAllBytes(again.Path, File.ReadAllBytes(baseMod.Path));
        ModFile Build(string file, string asm, ulong key, string sub = "", byte[]? s3sa = null)
        {
            var p = Path.Combine(docs, @"Mods\Packages", sub, file + ".package");
            Directory.CreateDirectory(Path.GetDirectoryName(p)!);
            File.WriteAllBytes(p, ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, key, s3sa ?? ModConflicts.S3saWrap(ModConflictsTests.Asm(asm, Guid.NewGuid(), [])))]));
            return new(p, Path.GetRelativePath(docs, p), new FileInfo(p).Length, ModKind.Script, true, false);
        }
        var basePkg = ModConflicts.Package.Open(File.ReadAllBytes(baseMod.Path));
        var otherKey = Build("BaseModOtherKey", "BaseMod", 2, s3sa: basePkg.Read(basePkg.Entries[0]));
        check(!new DuplicateAssembly().Check([baseMod, again, addon], null!, docs).Any() && !new DuplicateAssembly().Check([baseMod, otherKey], null!, docs).Any() && ModChecks.All.Any(c => c is DuplicateAssembly),
            "mod checks: identical copies of a script assembly, under one key or two, are no duplicate");
        // two builds at the same priority, or under two keys: named with both files; one turned off is not
        var newBuild = Build("BaseModNew", "BaseMod", 1, "High");
        var otherBuild = Build("BaseModOther", "BaseMod", 7);
        var twice = new DuplicateAssembly().Check([baseMod, newBuild], null!, docs).ToList();
        check(twice is [{ } dup] && dup.Finding.Text == DuplicateAssembly.Text && dup.Finding.Args[0] == "BaseMod" && dup.Finding.Args[1] == @"Packages\BaseMod.package, Packages\High\BaseModNew.package"
              && dup.Files.Count == 2 && !new DuplicateAssembly().Check([baseMod, newBuild with { Enabled = false }], null!, docs).Any()
              && new DuplicateAssembly().Check([baseMod, otherBuild], null!, docs).Count() == 1,
            "mod checks: two builds of a script assembly at the same priority, or under two keys, are named with both files, by their place in Mods; one turned off is not");
        // the copy the launcher installed is the one kept, never one to turn off
        var kept = new DuplicateAssembly().Check([baseMod, newBuild with { Locked = true }], null!, docs).ToList();
        check(kept is [{ Finding: { Text: DuplicateAssembly.TextKept, Args: [_, _, @"Packages\High\BaseModNew.package"] } }] && DuplicateAssembly.Is(kept[0].Finding.Text),
            "mod checks: of two builds, the launcher's copy is named as the one to keep");
        // under one key, the build in a folder of a strictly higher Resource.cfg priority overrides the other on purpose
        var cfgPath = Path.Combine(docs, "Mods", "Resource.cfg");
        File.WriteAllText(cfgPath, "Priority 500\nPackedFile Packages/*.package\nPriority 1200\nPackedFile Packages/High/*.package\n");
        check(!new DuplicateAssembly().Check([baseMod, newBuild], null!, docs).Any() && new DuplicateAssembly().Check([baseMod, otherBuild], null!, docs).Count() == 1,
            "mod checks: a build under the same key in a folder of a higher priority is an override, not a duplicate; under another key it is one");
        // a file two PackedFile lines reach has the first line's priority, in the mod check as in the conflict scan
        File.WriteAllText(cfgPath, "Priority 500\nPackedFile Packages/*.package\nPackedFile Packages/*/*.package\nPriority 1200\nPackedFile Packages/High/*.package\n");
        var scanned = ModConflicts.Scan(new() { Roots = { Path.Combine(docs, "Mods") } }).Conflicts;
        check(new DuplicateAssembly().Check([baseMod, newBuild], null!, docs).Count() == 1 && ModLibrary.PriorityOf(docs)!(@"Packages\High\BaseModNew.package") == 500
              && scanned.Any(c => c.Kind == "assembly" && c.Parties.Contains("BaseModNew")),
            $"mod checks: a file the cfg reaches twice has its first line's priority, so the mod check and the conflict scan agree ({string.Join(" / ", scanned.Select(c => c.Kind))})");
        File.Delete(cfgPath);
        // the game's own assemblies, as core mods carry them, are never a duplicate
        var core1 = Build("Core1", "Sims3GameplaySystems", 1);
        var core2 = Build("Core2", "Sims3GameplaySystems", 2);
        check(!new DuplicateAssembly().Check([core1, core2], null!, docs).Any(), "mod checks: two builds of a game assembly are no duplicate");
        // Tiny UI Fix's patched copy keeps the MVID of the build it patched: the mod updated since (another MVID) is named
        File.WriteAllText(cfgPath, "Priority 500\nPackedFile Packages/*.package\nPriority 1200\nPackedFile Packages/TinyUIFix/*.package\n");
        var (patchedMvid, tinyDir) = (Guid.NewGuid(), Path.Combine(docs, @"Mods\Packages\TinyUIFix"));
        Directory.CreateDirectory(tinyDir);
        var written = 0; // (each file a second newer: two builds written within one tick of the clock would look the same)
        ModFile Pkg(string path, params (string Asm, ulong Key, Guid Mvid, bool Patched)[] asms)
        {
            File.WriteAllBytes(path, ModConflicts.WritePackage(asms.Select(a => (ModConflicts.TypeS3sa, 0u, a.Key,
                ModConflicts.S3saWrap(ModConflictsTests.Asm(a.Asm, a.Mvid, [], events: a.Patched ? [("Patched", 1)] : null)))).ToList()));
            File.SetLastWriteTimeUtc(path, DateTime.UtcNow.AddSeconds(++written));
            return new(path, Path.GetRelativePath(docs, path), new FileInfo(path).Length, ModKind.Script, true, false);
        }
        var tiny = Pkg(Path.Combine(tinyDir, "tiny-ui-fix.package"), ("TinyUIFixForTS3", 1, Guid.NewGuid(), false), ("NRaasMC", 5, patchedMvid, true));
        var samePatched = Pkg(Path.Combine(docs, @"Mods\Packages\NRaas.package"), ("NRaasMC", 5, patchedMvid, false));
        var noStale = new TinyUiFixStale().Check([tiny, samePatched], null!, docs).ToList();
        var updated = Pkg(samePatched.Path, ("NRaasMC", 5, Guid.NewGuid(), false));
        var stale = new TinyUiFixStale().Check([tiny, updated], null!, docs).ToList();
        check(noStale.Count == 0 && stale is [{ Finding: { Text: TinyUiFixStale.Text, Severity: Severity.Warning, Args: ["NRaasMC"] } } st] && st.Files.SequenceEqual([tiny.Path, updated.Path])
              && ModChecks.All.Any(c => c is TinyUiFixStale) && !new DuplicateAssembly().Check([tiny, updated], null!, docs).Any(),
            "mod checks: Tiny UI Fix made for an older build of a mod it overrides is named with both files; for the same build it is not");
        var other = Pkg(Path.Combine(tinyDir, "override.package"), ("NRaasMC", 5, Guid.NewGuid(), true));
        check(!new TinyUiFixStale().Check([other, updated], null!, docs).Any(), "mod checks: another mod's override with another MVID is no stale Tiny UI Fix");
        // only the copy the game would load without Tiny UI Fix counts: not an old loose copy below it, nor an older Tiny UI Fix package
        File.WriteAllText(cfgPath, "Priority 300\nPackedFile Packages/Old/*.package\nPriority 500\nPackedFile Packages/*.package\nPriority 1200\nPackedFile Packages/TinyUIFix/*.package\n");
        var oldDir = Path.Combine(docs, @"Mods\Packages\Old");
        Directory.CreateDirectory(oldDir);
        var oldLoose = Pkg(Path.Combine(oldDir, "NRaasOld.package"), ("NRaasMC", 5, Guid.NewGuid(), false));
        var oldTiny = Pkg(Path.Combine(oldDir, "tiny-ui-fix old.package"), ("TinyUIFixForTS3", 1, Guid.NewGuid(), false), ("NRaasMC", 5, Guid.NewGuid(), true));
        var current = Pkg(updated.Path, ("NRaasMC", 5, patchedMvid, false));
        check(!new TinyUiFixStale().Check([tiny, current, oldLoose, oldTiny], null!, docs).Any(),
            "mod checks: an old loose copy below the mod Tiny UI Fix matches, or an older Tiny UI Fix package, is no stale Tiny UI Fix");
        Directory.Delete(oldDir, true);
        Directory.Delete(tinyDir, true);
        File.Delete(updated.Path);
        File.Delete(cfgPath);
        foreach (var f in new[] { otherKey, newBuild, otherBuild, core1, core2 }) File.Delete(f.Path);
        File.Delete(again.Path);
        File.Delete(twoPath);
        File.Delete(addon.Path);
        File.Delete(baseMod.Path);

        var r = ScriptErrors.Read(docs, DateTime.Now.AddDays(-1), mods);
        var fixture = r.ByMod.FirstOrDefault(m => m.Mod == "fixturemod");
        check(r.Total == 5 && fixture is { Count: 2 } && fixture.Files.SequenceEqual([pkg]),
            "script errors: the frame in a mod's assembly ties the error to its package (malformed, huge and empty logs read without throwing; the old one left out)");
        check(r.ByMod.Any(m => m.Mod is null && m.Count == 1) && r.ByMod.Any(m => m.Mod == "SomeMod") && r.ByMod.Any(m => m.Mod == "Crashy.asi" && m.Crashes == 1),
            "script errors: game-only stacks, a mod's own log and the game's crash log are told apart");
        check(!r.ByMod.Any(m => m.Mod == "GoneMod") && ScriptErrors.Read(docs, DateTime.Now.AddDays(-1), null).ByMod.Any(m => m.Mod == "GoneMod"),
            "script errors: a removed mod's old logs drop out (a crash in something that is no mod, such as Crashy.asi, stays)");
        check(r.Summary.Args[0] == "5" && r.Summary.Args[2] == "fixturemod" && ScriptErrors.Findings(r).Any(f => f.Finding.Args.Contains("fixturemod") && f.Files.Count > 0) && ScriptErrors.Read(docs, DateTime.Now.AddDays(-60), mods).Total == 6,
            "script errors: summary, findings and the time window");
        string Crashes(int n) => ScriptErrors.Findings(r with { ByMod = [r.ByMod.First(m => m.Mod == "Crashy.asi") with { Count = n, Crashes = n }] }).Single().Finding.Severity.ToString();
        // one the player ignored stays ignored whatever its count and date, and no other finding goes with it
        Health.Item Stab(string text, params string[] args) => new(new Finding(Severity.Warning, text, args), HealthArea.Stability, []);
        check(Stab("{0} in {1} since {2}", "3", "Mod", DateTime.Now.ToString("d")).Id == Stab("{0} in {1} since {2}", "12", "Mod", DateTime.Now.AddDays(-3).ToString("g")).Id
              && Stab("{0} in {1}", "3", "Save1").Id != Stab("{0} in {1}", "3", "Save2").Id && (Stab("x") with { Files = ["a1.package"] }).Id != (Stab("x") with { Files = ["a2.package"] }).Id,
              "health: what an ignored finding is known by does not change with counts and dates, and no other goes with it");
        check(Crashes(1) == "Info" && Crashes(2) == "Info" && Crashes(ScriptErrors.CrashPattern) == "Warning",
            $"script errors: one or two crashes in a place are a note, {ScriptErrors.CrashPattern} a warning ({Crashes(1)}, {Crashes(2)}, {Crashes(3)})");
        // a mod that only started the action (a hook over the game's own method, or one far up the stack) is not the cause; the
        // one that called the game code that threw is
        var far = Path.Combine(docs, "ScriptError_PC__far.xml");
        string? Blamed(params string[] frames)
        {
            File.WriteAllText(far, ErrorTrap(frames));
            return ScriptErrors.Read(docs, DateTime.Now.AddDays(-1), mods).Errors.Single(e => e.Log == far).Mod;
        }
        const string Game = "Sims3.Gameplay.Core.Sims3.Gameplay.Core.";
        check(Blamed(Game + "Route:Do", Game + "Route:Single", Game + "Sim:Go", Game + "GoHome:Walk", "Fixture.Fixture.Entry:Run") is null
              && Blamed(Game + "GoHome:RunOrig", "Fixture.Fixture.Entry:Run") is null && Blamed(Game + "GoHome:Run", "Fixture.Fixture.Entry:Run") is null
              && Blamed("System.Collections.System.Collections.List`1:get_Item", "Fixture.Fixture.Entry:Run") == "fixturemod"
              && Blamed(Game + "Household:Add", "Fixture.Fixture.Entry:Run") == "fixturemod" && Blamed(Game + "Other.Entry:Add") is null,
            "script errors: a mod is named when it threw or made the call that threw, not for being further down the stack");
        File.Delete(far);
        // two older crashes, before the window asked for (the last game start) but within the week
        foreach (var n in new[] { 1, 2 })
        {
            var old = Path.Combine(docs, $"xcpt PC 30-01-0{n} 09.00.00.txt");
            File.Copy(Path.Combine(docs, "xcpt PC 30-01-01 10.00.00.txt"), old);
            File.SetLastWriteTime(old, DateTime.Now.AddDays(-2 - n));
        }
        var week = ScriptErrors.Read(docs, DateTime.Now.AddDays(-1), mods);
        check(week.ByMod.Any(m => m.Mod == "Crashy.asi" && m.Crashes == 3) && week.Total == 7 && ScriptErrors.Findings(week).Any(f => f.Finding.Severity == Severity.Warning && f.Finding.Args.Contains("Crashy.asi")),
            $"script errors: the week's crashes count toward the pattern, whatever the script window ({week.Total})");
        // who a crash is put on: a fault in the game called straight from a mod is that mod's; a fault deep in a hook's own code
        // is the hook's, whatever mod sits further down the stack
        static string Xcpt(string fault, params string[] frames) =>
            $"[Exception info]\r\ntype: ACCESS_VIOLATION reading from address 0x00000000 (NULL)\r\naddress: 0x00401000 \"{fault}\":0x0001:0x00001000\r\n\r\n[Call stack]\r\n"
            + string.Concat(frames.Select(x => $"{x}\r\n0x00401000\r\n\r\n")) + "\r\n[Stack data]\r\n";
        const string Exe = @"C:\G\Game\Bin\TS3W.exe", Hooky = @"C:\G\Game\Bin\Hooky.asi", Apex = @"C:\G\Game\Bin\ApexRadiance.asi";
        var called = Path.Combine(docs, "xcpt PC 30-02-01 10.00.00.txt");
        var deep = Path.Combine(docs, "xcpt PC 30-02-01 11.00.00.txt");
        File.WriteAllText(called, Xcpt(Exe, Exe, Hooky, Exe, Apex));
        File.WriteAllText(deep, Xcpt(Apex, Apex, Apex, Apex, Apex, Hooky, Exe));
        var who = ScriptErrors.Read(docs, DateTime.Now.AddDays(-1), mods);
        check(who.Errors.Any(e => e.Log == called && e.Mod == "Hooky.asi" && e.Why == "called" && e.Exception == "TS3W.exe")
              && who.Errors.Any(e => e.Log == deep && e.Mod == "Apex Radiance" && e.Why is null),
            "crashes: a fault in the game called straight from a mod is that mod's; deep in a hook's own code it is the hook's");
        File.Delete(called);
        File.Delete(deep);
        // the timeline: a crash inside a session is that session's end; a freeze with a GPU driver error at that moment is the
        // driver's; a freeze outside any session is an entry of its own
        var t0 = DateTime.Now.AddHours(-5);
        var played = new SessionInfo(t0, TimeSpan.FromMinutes(20), 1L << 30, SessionEnd.Crash, -1073741819);
        var inside = new ScriptErrors.Error(t0.AddMinutes(20), "Hooky.asi", [], "ACCESS_VIOLATION", true, "x");
        var hang = new CrashEvidence.WinEvent(t0.AddHours(2), "hang", "");
        var gpu = new CrashEvidence.WinEvent(t0.AddHours(2).AddSeconds(-20), "gpu", "nvlddmkm 13");
        var tl = CrashTimeline.Build([played], [inside], [hang, gpu], null, docs, null);
        check(tl.Count == 2 && tl[1].End == CrashTimeline.Ending.Crash && tl[1].Culprit == "Hooky.asi" && tl[1].Played == played.Played
              && tl[0].End == CrashTimeline.Ending.Froze && tl[0].Why == "driver" && tl[0].Clues.Any(c => c.Source == "Graphics driver"),
            "timeline: a crash ends its session, a freeze with a GPU driver error is the driver's, with the clues that say so");
        Health.Item Err(string text, Action? fix = null) { var f = new Finding(Severity.Error, text, [], fix); return new(f, Health.AreaOf(f), []); }
        check(Health.StateOf([Err("Apex Radiance is not installed in this game.")]) == HealthState.Blocked && Health.StateOf([Err("No ASI loader in Game\\Bin: x")]) == HealthState.Blocked
            && Health.StateOf([Err("Sims 3 Modernization's ts3native is the build for the other edition and does nothing."), Err("{0} is missing: the RTX Remix bridge does not start.")]) == HealthState.NeedsYou
            && Health.StateOf([Err("{0} in Game\\Bin loads a second copy of Apex Radiance.", () => { })]) == HealthState.NeedsYou,
            "state: blocked only by an unfixable error in Apex Radiance or the ASI loader");
    }

    static void SavesCheck(Action<bool, string> check, string docs)
    {
        var good = Path.Combine(docs, @"Saves\Good.sims3");
        Write(Path.Combine(good, "Meta.data"), "meta");
        Package(Path.Combine(good, "Riverview_0x00000000.nhd"), 4000);
        Package(Path.Combine(good, "TravelDB.package"), 100);
        var bad = Path.Combine(docs, @"Saves\Broken.sims3");
        Write(Path.Combine(bad, "Meta.data"), "meta");
        Write(Path.Combine(bad, "TravelDB.package"), "travel");
        var empty = Path.Combine(docs, @"Saves\Empty.sims3");
        Write(Path.Combine(empty, "Meta.data"), "meta");
        Write(Path.Combine(empty, "Riverview_0x00000000.nhd"), "");
        // a world file the game stopped writing halfway: its header is there, its index is not
        var cut = Path.Combine(docs, @"Saves\Cut.sims3");
        Write(Path.Combine(cut, "Meta.data"), "meta");
        Package(Path.Combine(cut, "Riverview_0x00000000.nhd"), 4000);
        using (var h = File.OpenWrite(Path.Combine(cut, "Riverview_0x00000000.nhd"))) h.SetLength(3000);

        var r = SaveHealth.Check(docs);
        var g = r.First(x => x.Save.Name == "Good");
        check(r.Count == 4 && g.Incomplete is null && g.Bytes == 4104 && r.First(x => x.Save.Name == "Broken").Incomplete == "no .nhd world file"
              && r.First(x => x.Save.Name == "Empty").Incomplete!.Contains("empty") && r.First(x => x.Save.Name == "Cut").Incomplete!.Contains("cut short"),
            "saves: complete, missing .nhd, zero-size and cut-short parts are told apart");

        Games.IsRunning = () => true;
        var playing = SaveHealth.Findings(r, docs).Count(x => x.Text.Contains("incomplete"));
        Games.IsRunning = () => false;
        var f = SaveHealth.Findings(r, docs);
        check(playing == 0 && f.Count(x => x.Text.Contains("incomplete")) == 3 && f.Any(x => x.Text.Contains("no backup") && x.Args[0] == "Good" && x.CanApply),
            "saves: findings, with a backup offered; none says incomplete while the game runs (it may be saving)");
        f.First(x => x.Text.Contains("no backup") && x.Args[0] == "Good").Fix!();
        Package(Path.Combine(good, "Riverview_0x00000000.nhd"), 40 << 20);
        var again = SaveHealth.Check(docs).First(x => x.Save.Name == "Good");
        // (a zip whose name differs only in case, as a case-only rename leaves them, is still this save's)
        var zip = Directory.GetFiles(Saves.BackupDir(docs), "Good *.zip").Single();
        File.Move(zip, Path.Combine(Path.GetDirectoryName(zip)!, "good" + Path.GetFileName(zip)[4..]));
        check(SaveHealth.LastBackup(again.Save, docs) is not null && again.LastBackup is not null && again.History.Count == 2 && File.Exists(Path.Combine(Paths.Data, "save-sizes.json")),
            "saves: the size history is kept and the launcher's backup is found");
        check(SaveHealth.Findings([again], docs).Any(x => x.Text.Contains("grew")), "saves: fast growth is reported");
    }

    static void Sessions(Action<bool, string> check)
    {
        // the EA app takes a start over: the exe ends at once, the Sims 3 launcher opens and the player presses Play there later
        {
            var dir = Directory.CreateTempSubdirectory("ApexSessionTest-").FullName;
            System.Diagnostics.Process Fake(string exe, string args)
            {
                var to = Path.Combine(dir, exe);
                File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), to);
                return System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(to, args) { UseShellExecute = false, RedirectStandardInput = true })!;
            }
            using var launcher = Fake("Sims3Launcher.exe", "/c \"set /p x=\"");
            using var stub = Fake("Stub.exe", "/c exit 0");
            stub.WaitForExit();
            var watch = Task.Run(() => new Session(stub).WatchAsync(interval: TimeSpan.FromMilliseconds(50)));
            var waits = !watch.Wait(3000);
            using var game = Fake("TS3.exe", "/c \"set /p x= & exit 7\"");
            launcher.StandardInput.Close();
            launcher.WaitForExit();
            var follows = !watch.Wait(3000);
            game.StandardInput.Close();
            var end = watch.GetAwaiter().GetResult();
            check(waits && follows && end.ExitCode == 7, "sessions: a start that opens the Sims 3 launcher is followed until the game started there ends");
            game.WaitForExit();
            try { Directory.Delete(dir, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }

        var t = DateTime.Now.AddDays(-1);
        for (var i = 0; i < 25; i++) SessionHistory.Add(new(t.AddMinutes(i), TimeSpan.FromMinutes(30), (i == 24 ? 3_500L : 1_000L) << 20, i == 24 ? SessionEnd.LowMemory : SessionEnd.Normal, 0));
        var list = SessionHistory.List();
        check(list.Count == SessionHistory.Keep && list[0].Started == t.AddMinutes(24) && list[0].End == SessionEnd.LowMemory && list[^1].Started == t.AddMinutes(5),
            "sessions: the newest 20 are kept, newest first, and read back");
        check(SessionHistory.Check().Any(f => f.Text.Contains("ran out of memory") && f.Args[2] == "3500"), "sessions: a low-memory end is reported with its peak");
        File.WriteAllText(Path.Combine(Paths.Data, "sessions.json"), "{ not json");
        check(SessionHistory.List().Count == 0 && SessionHistory.Check().Count == 0, "sessions: a damaged file reads as no history");
        File.Delete(Path.Combine(Paths.Data, "sessions.json"));

        // the game as the EA app starts it: a process found, not started here
        using var child = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", "/c \"set /p x= & exit -1073741819\"") { UseShellExecute = false, RedirectStandardInput = true })!;
        using var found = System.Diagnostics.Process.GetProcessById(child.Id);
        _ = new Session(found);
        child.StandardInput.Close();
        child.WaitForExit();
        var code = 0;
        try { code = found.HasExited ? found.ExitCode : 0; } catch (InvalidOperationException) { }
        check(Session.Classify(code, 0) == SessionEnd.Crash, $"sessions: the crash code of a game the EA app started is read (0x{code:X8})");
    }

    static void Places(Action<bool, string> check)
    {
        var old = PlaceChecks.OneDriveRoots;
        PlaceChecks.OneDriveRoots = () => [@"D:\Sync\Cloud"];
        try
        {
            check(PlaceChecks.InOneDrive(@"D:\Sync\Cloud\Documents\Electronic Arts\The Sims 3") && PlaceChecks.InOneDrive(@"E:\OneDrive - Work\Documents")
                  && !PlaceChecks.InOneDrive(@"D:\Sync\CloudOther\Documents") && !PlaceChecks.InOneDrive(@"D:\Documents\Electronic Arts"),
                "places: Documents in OneDrive is detected by its root or its folder name");
            var g = new Game(@"D:\Games\The Sims 3", @"D:\Games\The Sims 3\Game\Bin", "TS3W.exe", Edition.Steam, "1.67.2");
            check(PlaceChecks.Check(g, @"D:\Sync\Cloud\Docs").Any(f => f.Text.Contains("OneDrive")), "places: the OneDrive finding");
            var unc = g with { Root = @"\\server\share\The Sims 3" };
            check(PlaceChecks.Check(unc, @"D:\Docs").Any(f => f.Text.Contains("network")), "places: a game on a network share is reported");
        }
        finally { PlaceChecks.OneDriveRoots = old; }
    }

    static void Conflicts(Action<bool, string> check, string root)
    {
        var docs = Path.Combine(root, "Docs");
        var bin = Path.Combine(root, @"The Sims 3\Game\Bin");
        Directory.CreateDirectory(bin);
        File.WriteAllText(Path.Combine(bin, "TS3W.exe"), "exe");
        var g = new Game(Path.Combine(root, "The Sims 3"), bin, "TS3W.exe", Edition.Steam, "1.67.2");
        var packages = Path.Combine(docs, @"Mods\Packages");
        Directory.CreateDirectory(packages);
        byte[] Res(ulong inst, string data) => ModConflicts.WritePackage([(0x0333406Cu, 0u, inst, Encoding.UTF8.GetBytes(data))]);
        File.WriteAllBytes(Path.Combine(packages, "alpha.package"), Res(1, "alpha tuning"));
        File.WriteAllBytes(Path.Combine(packages, "beta.package"), Res(1, "beta tuning"));
        File.WriteAllBytes(Path.Combine(packages, "copy1.package"), Res(2, "same"));
        File.WriteAllBytes(Path.Combine(packages, "copy2.package"), Res(2, "same"));
        List<ModFile> Mods() => Directory.EnumerateFiles(packages).Select(p => new ModFile(p, Path.Combine("Mods", "Packages", Path.GetFileName(p)), new FileInfo(p).Length, ModKind.Package, true, false)).ToList();

        var c = new ConflictCheck { Offline = true };
        var f = c.Check(Mods(), g, docs).ToList();
        var conflict = f.FirstOrDefault(x => x.Finding.Severity == Severity.Warning && x.Files.Any(p => p.EndsWith("alpha.package")));
        check(c.Scans == 1 && conflict is not null && conflict.Files.Count == 2 && conflict.Files.All(p => p.EndsWith("alpha.package") || p.EndsWith("beta.package"))
              && conflict.Finding.Args.Length == 2, "conflicts: two mods with one key and different bytes are a Warning tied to both files, with the likely winner");
        var dup = c.Found.SingleOrDefault(x => x.Title == "The same mod installed twice");
        check(dup is { Level: ConflictLevel.Look, CanOrder: false, Finding.Severity: Severity.Warning } && dup.Files.Select(Path.GetFileName).Order().SequenceEqual(["copy1.package", "copy2.package"])
              && f.Any(x => ReferenceEquals(x.Finding, dup.Finding) && x.Files.Count == 2),
            "conflicts: identical copies are a Health warning tied to both files");
        check(ModConflict.Of(new ConflictEntry("duplicate", "duplicate copy: script assembly X (same build) in 2 mods", ["X", "X"], null) { Labels = ["Mods/Packages/X.package", "Mods/Packages/Scripts/X.package"] }, ["a", "b"])
              is { Level: ConflictLevel.Fix } same && same.Names.Distinct().Count() == 2 && same.Names[1].Contains("Scripts"),
            "conflicts: one script build twice must be fixed, and two copies with one name show their folders");

        var only = c.Found.Single(x => !ReferenceEquals(x, dup));
        check(only is { Level: ConflictLevel.Look, Files.Length: 2, SayArgs.Length: 2 } && !new ConflictCheck { Offline = true, Ignored = [only.Id] }.Check(Mods(), g, docs).Any(x => x.Finding.Severity == Severity.Warning && x.Files.Any(p => p.EndsWith("alpha.package"))),
            "conflicts: a game data conflict is one to look at, and an ignored one warns no more");
        ModConflict Kind(string kind, string text, params string[] parties) => ModConflict.Of(new ConflictEntry(kind, text, parties, null), []);
        var debug = Kind("interaction", "2 mods replace Sims3.Gameplay.Abstracts.GameObject+DEBUG_Clone (store its Singleton): the last one to run wins", "icarusallsorts.Transmogrifier", "S3DecoratingTools_V.1.2");
        check(debug is { Level: ConflictLevel.Small, Finding: null } && Kind("assembly", "x", "a", "b").Level == ConflictLevel.Fix && Kind("core mod", "x", "a", "b").Level == ConflictLevel.Fix
              && Kind("resource key", "3 shared keys with different content (STBL 2, _IMG 1; 4 identical): x", "a", "b").Level == ConflictLevel.Small
              && Kind("resource key", "3 shared keys with different content (STBL 2, _XML 1): x", "a", "b").Level == ConflictLevel.Look, "conflicts: the level follows what is at stake");
        check(debug.Id == Kind("interaction", "2 mods replace Sims3.Gameplay.Abstracts.GameObject+DEBUG_Clone (store its Singleton): x", "S3DecoratingTools_V.1.3", "icarusallsorts.Transmogrifier").Id
              && debug.Id != Kind("interaction", "2 mods replace Other+Thing (store its Singleton): x", "icarusallsorts.Transmogrifier", "S3DecoratingTools_V.1.2").Id,
            "conflicts: an ignored conflict is the same one after a mod's update, and no other");
        var backup = Path.Combine(Manifest.DirOf(bin), "restore", "p");
        Directory.CreateDirectory(backup);
        File.WriteAllBytes(Path.Combine(backup, "0-Old.asi"), [1, 2]);
        File.WriteAllBytes(Path.Combine(bin, "Real.asi"), [1, 2]);
        check(ModConflicts.Scan(new ModConflicts.Options { Bin = bin }).Summary["asi"] == 1, "conflicts: the plugins the launcher's restore points keep are not mods");
        File.Delete(Path.Combine(bin, "Real.asi"));
        Directory.Delete(Manifest.DirOf(bin), true);

        var again = new ConflictCheck { Offline = true };
        again.Check(Mods(), g, docs).ToList();
        check(again.Scans == 0 && again.Found.Count == 2, "conflicts: an unchanged Mods folder reuses the kept result");
        File.SetLastWriteTimeUtc(Path.Combine(packages, "beta.package"), DateTime.UtcNow.AddMinutes(1));
        again.Check(Mods(), g, docs).ToList();
        check(again.Scans == 1, "conflicts: a changed file scans again");
        var gameScripts = Path.Combine(bin, "scripts.package");
        File.WriteAllBytes(gameScripts, Res(7, "game"));
        var patched = new ConflictCheck { Offline = true };
        patched.Check(Mods(), g, docs).ToList();
        File.Delete(gameScripts);
        check(patched.Scans == 1, "conflicts: a changed game script package scans again, with no mod changed");

        // what Resource.cfg loads counts, also when no mod file changed
        var cfg = Path.Combine(docs, "Mods", "Resource.cfg");
        File.WriteAllText(cfg, "Priority 500\nPackedFile Other/*.package\n");
        check(!again.Check(Mods(), g, docs).Any() && again.Scans == 2, "conflicts: a changed Resource.cfg scans again");
        File.WriteAllText(cfg, "Priority 500\nPackedFile Packages/*.package\nPackedFile Packages/*/*.package\n");
        check(again.Check(Mods(), g, docs).Any() && again.Scans == 3, "conflicts: and finds the conflict it hid");
        List<ModFile> All() => Directory.EnumerateFiles(packages, "*.package", SearchOption.AllDirectories).Select(p => new ModFile(p, Path.GetRelativePath(docs, p), new FileInfo(p).Length, ModKind.Package, true, false)).ToList();
        // two files of one name: each party is its own file
        var twin = Path.Combine(packages, "Old", "alpha.package");
        Directory.CreateDirectory(Path.GetDirectoryName(twin)!);
        File.WriteAllBytes(twin, Res(1, "alpha tuning, older"));
        again.Check(All(), g, docs).ToList();
        check(again.Found.Where(x => x.Title != "The same mod installed twice").ToList() is [{ Parties.Length: 3 } t] && t.Files.Order().SequenceEqual(new[] { twin, Path.Combine(packages, "alpha.package"), Path.Combine(packages, "beta.package") }.Order())
              && t.Labels.Select(Path.GetFileName).SequenceEqual(t.Files.Select(Path.GetFileName)), "conflicts: two mods of one name are two files");
        Directory.Delete(Path.GetDirectoryName(twin)!, true);
        // two versions of a mod, each against another on its own data: both show, under the one id an ignore keeps
        var versions = new[] { "Mod_v1", "Mod_v2", "X" }.Select(n => Path.Combine(packages, n + ".package")).ToArray();
        byte[] Two(string data, params ulong[] at) => ModConflicts.WritePackage(at.Select(i => (0x0333406Cu, 0u, i, Encoding.UTF8.GetBytes(data))).ToArray());
        File.WriteAllBytes(versions[0], Two("v1", 11));
        File.WriteAllBytes(versions[1], Two("v2", 12));
        File.WriteAllBytes(versions[2], Two("x", 11, 12));
        again.Check(All(), g, docs).ToList();
        var both = again.Found.Where(x => x.Parties.Contains("X")).ToList();
        check(both.Count == 2 && both[0].Id == both[1].Id && both[0].Key != both[1].Key && both.SelectMany(x => x.Parties).Order().SequenceEqual(["Mod_v1", "Mod_v2", "X", "X"]),
            "conflicts: one conflict each for two versions of a mod against another");
        foreach (var v in versions) File.Delete(v);
        // a damaged package (an index size no file has) is left out, and the rest is checked
        var damaged = Path.Combine(packages, "damaged.package");
        var bytes = Res(3, "damaged");
        bytes[47] = 0x80;
        File.WriteAllBytes(damaged, bytes);
        check(again.Check(All(), g, docs).Any(x => x.Finding.Severity == Severity.Warning) && again.Last is not null, "conflicts: a damaged package does not stop the check");
        File.Delete(damaged);
        // a check that failed is not taken for the one before it
        again.Check(Mods(), g, docs).ToList();
        var failing = false;
        var later = new ConflictCheck { Offline = true, Scan = o => failing ? throw new InvalidOperationException("broken scan") : ModConflicts.Scan(o) };
        later.Check(Mods(), g, docs).ToList();
        var first = later.Last;
        failing = true;
        File.AppendAllText(cfg, "# other\n");
        try { later.Check(Mods(), g, docs).ToList(); } catch (AggregateException) { }
        var tried = later.Scans;
        later.Check(Mods(), g, docs).ToList();
        check(first is not null && later.Last is null && later.Scans == tried, "conflicts: a check that failed leaves no result of the one before, and is not run again for the same mods");
        File.Delete(cfg);

        var s = Scan.Run(g, docs);
        var broken = new ConflictCheck { Offline = true, Scan = _ => throw new InvalidOperationException("broken scan") };
        File.Delete(Path.Combine(Paths.Data, "conflicts.json"));
        var items = Health.Gather(g, s, docs, null, Mods(), broken);
        check(items.Count > 0 && items.Any(i => i.Area == HealthArea.Saves || i.Area == HealthArea.Disk || i.Finding.Text.Contains("not installed")) && !items.Any(i => i.Finding.Text.Contains("likely wins")),
            "conflicts: a scan that throws leaves the other Health checks in place");
        var counting = new ConflictCheck { Offline = true, Scan = o => throw new InvalidOperationException("Play ran the conflict scan") };
        var play = Health.Gather(g, s, docs, null, Mods(), counting, beforePlay: true);
        var full = items.Where(i => i.Area is not (HealthArea.Mods or HealthArea.Saves or HealthArea.Disk or HealthArea.Stability)).Select(i => i.Finding.Text).ToList();
        check(play.All(i => i.Area is not (HealthArea.Saves or HealthArea.Disk or HealthArea.Stability)) && counting.Scans == 0
              && play.Select(i => i.Finding.Text).Where(t => full.Contains(t)).Count() == full.Count && play.Where(Health.StopsApex).Count() == items.Where(Health.StopsApex).Count(),
            "health: the check before Play has the files and compatibility findings only, no conflict scan, and the same blockers");
        var (log, failed) = (Engine.Log, 0);
        Engine.Log = _ => failed++;
        List<Health.Item> rest;
        try { rest = Health.Gather(null!, s, docs, null); } finally { Engine.Log = log; }
        check(failed > 0 && rest.Count > 0, $"health: a file or compatibility check that throws is logged and the others still run ({failed} failed, {rest.Count} items)");
        var slow = new ConflictCheck { Offline = true, Timeout = TimeSpan.FromMilliseconds(100), Scan = o => { Thread.Sleep(1500); return ModConflicts.Scan(o); } };
        var t0 = DateTime.Now;
        check(!slow.Check(Mods(), g, docs).Any() && slow.Last is null && DateTime.Now - t0 < TimeSpan.FromSeconds(1.4), "conflicts: a scan over its time limit returns nothing at once, marked as not finished for the Health page");
        Thread.Sleep(2000);
        var warm = new ConflictCheck { Offline = true };
        warm.Check(Mods(), g, docs).ToList();
        check(warm.Scans == 0, "conflicts: the slow scan finished in the background and is reused");
        File.Delete(Path.Combine(Paths.Data, "conflicts.json"));
        var (one, two) = (new ConflictCheck { Offline = true, Scan = o => { Thread.Sleep(500); return ModConflicts.Scan(o); } }, new ConflictCheck { Offline = true });
        Parallel.Invoke(() => one.Check(Mods(), g, docs).ToList(), () => { Thread.Sleep(100); two.Check(Mods(), g, docs).ToList(); });
        check(one.Scans + two.Scans == 1 && two.Last is not null, $"conflicts: a second check while one scans waits on it, no second scan ({one.Scans} + {two.Scans})");

        // a scan that failed on a file held a moment (an antivirus) runs again at the next check
        File.WriteAllBytes(Path.Combine(packages, "flaky.package"), Res(7, "flaky"));
        var flaky = new ConflictCheck { Offline = true, Scan = _ => throw new IOException("held") };
        try { flaky.Check(Mods(), g, docs).ToList(); } catch (AggregateException) { }
        var flakyScans = flaky.Scans;
        try { flaky.Check(Mods(), g, docs).ToList(); } catch (AggregateException) { }
        check(flaky.Scans == flakyScans + 1, "conflicts: a scan that failed on a held file runs again at the next check");
        File.Delete(Path.Combine(packages, "flaky.package"));

        // one script build in two mods: no finding in Health, from either check
        var dupAsm = ModConflicts.S3saWrap(ModConflictsTests.Asm("DupAsm", Guid.NewGuid(), []));
        File.WriteAllBytes(Path.Combine(packages, "dupA.package"), ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 1ul, dupAsm)]));
        File.WriteAllBytes(Path.Combine(packages, "dupB.package"), ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 2ul, dupAsm)]));
        var oneBuild = Health.Gather(g, Scan.Run(g, docs), docs, null, Mods(), new ConflictCheck { Offline = true }).Where(i => i.Files.Any(p => p.EndsWith("dupA.package"))).ToList();
        check(oneBuild.Count == 0, $"health: one script build in two mods is no finding ({oneBuild.Count})");
        // two builds of one script assembly in two mods: Health says it once, as the conflict scan's finding
        File.WriteAllBytes(Path.Combine(packages, "dupB.package"), ModConflicts.WritePackage([(ModConflicts.TypeS3sa, 0u, 2ul, ModConflicts.S3saWrap(ModConflictsTests.Asm("DupAsm", Guid.NewGuid(), [])))]));
        var said = Health.Gather(g, Scan.Run(g, docs), docs, null, Mods(), new ConflictCheck { Offline = true }).Where(i => i.Files.Any(p => p.EndsWith("dupA.package"))).ToList();
        check(said is [{ Conflict: true }], $"health: two builds of a script assembly in two mods are said once ({said.Count})");
        File.Delete(Path.Combine(packages, "dupA.package"));
        File.Delete(Path.Combine(packages, "dupB.package"));

        // an index whose entries have no compressed/committed tail is read as Dbpf.Index reads it
        var head = new byte[96];
        "DBPF"u8.CopyTo(head);
        BitConverter.TryWriteBytes(head.AsSpan(36), 2u);
        BitConverter.TryWriteBytes(head.AsSpan(44), 4u + 2 * 28);
        var idx = new byte[4 + 2 * 28];
        for (var i = 0; i < 2; i++)
            foreach (var (at, v) in new[] { (0, 0x0333406Cu), (4, 0u), (8, 0u), (12, (uint)(i + 5)), (16, 96u), (20, 3u), (24, 3u) }) BitConverter.TryWriteBytes(idx.AsSpan(4 + i * 28 + at), v);
        BitConverter.TryWriteBytes(head.AsSpan(64), 96u + 3);
        var noTail = Path.Combine(root, "notail.package");
        File.WriteAllBytes(noTail, [.. head, .. "abc"u8.ToArray(), .. idx]);
        check(ModConflicts.Package.Open(noTail).Entries is [{ Instance: 5, FileSize: 3 }, { Instance: 6, FileSize: 3, Compressed: 0 }], "conflicts: an index without the entries' tail is read entry by entry");
        File.Delete(noTail);
    }

    // read-only on the player's folders: what each analyzer finds
    static void Real()
    {
        var docs = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "Electronic Arts", "The Sims 3");
        var g = Games.FromFolder(Environment.GetEnvironmentVariable("APEX_HEALTH_GAME") ?? "") ?? Games.Detect().FirstOrDefault();
        Console.WriteLine($"REAL docs={docs} game={g?.Root}");
        if (System.Diagnostics.Process.GetProcessesByName("TS3W").Length + System.Diagnostics.Process.GetProcessesByName("TS3").Length > 0) { Console.WriteLine("REAL skipped: the game is running"); return; }
        var caches = GameCaches.List(docs);
        Console.WriteLine($"REAL caches: {caches.Count} files, {caches.Sum(c => c.Size) >> 20} MB");
        foreach (var grp in caches.GroupBy(c => Path.GetDirectoryName(c.Rel) is { Length: > 0 } d ? d : c.Rel)) Console.WriteLine($"  {grp.Key}: {grp.Count()} files {grp.Sum(c => c.Size) >> 20} MB");
        foreach (var s in SaveHealth.Check(docs, record: false))
            Console.WriteLine($"REAL save {s.Save.Name}: {s.Bytes >> 20} MB, incomplete={s.Incomplete ?? "no"}, last backup={s.LastBackup?.ToString("g") ?? "none"}");
        foreach (var f in SaveHealth.Findings(SaveHealth.Check(docs, record: false), docs)) Console.WriteLine("  finding: " + string.Format(f.Text, f.Args));
        var mods = g is null ? null : Mods.List(g, docs, kinds: false);
        var r = ScriptErrors.Read(docs, DateTime.Now.AddDays(-30), mods);
        Console.WriteLine($"REAL script errors (30 days): {r.Total}; " + string.Format(r.Summary.Text, r.Summary.Args));
        foreach (var m in r.ByMod) Console.WriteLine($"  {m.Mod ?? "(game)"}: {m.Count} ({m.Crashes} crashes), newest {m.Newest:g}, {m.Exception}, files {string.Join(", ", m.Files.Select(Path.GetFileName))}");
        Paths.LocalAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData); // (the player's own session record)
        var week = ScriptErrors.Read(docs, DateTime.Now.AddDays(-7), mods);
        foreach (var e in CrashTimeline.Build(SessionHistory.List(), week.Errors, CrashEvidence.Windows(DateTime.Now.AddDays(-7)), ScriptErrors.ApexReport(docs), docs, g?.Bin))
        {
            Console.WriteLine($"REAL timeline {e.When:g} x{e.Count} {e.End} culprit={e.Culprit ?? "-"} why={e.Why ?? "-"} into={e.Into ?? "-"} earlier={e.Earlier} renderer={e.Renderer} peak={e.Peak >> 20}MB");
            foreach (var cl in e.Clues) Console.WriteLine($"    [{cl.Source}] " + string.Format(cl.Text, cl.Args));
        }
        if (g is null) return;
        foreach (var f in PlaceChecks.Check(g, docs)) Console.WriteLine("REAL place: " + string.Format(f.Text, f.Args));
        Console.WriteLine($"REAL places: OneDrive={PlaceChecks.InOneDrive(docs)}");
        var c = new ConflictCheck { Offline = true, Timeout = TimeSpan.FromMinutes(5) };
        var t0 = DateTime.Now;
        var found = c.Check(mods!, g, docs).ToList();
        Console.WriteLine($"REAL conflicts: {mods!.Count} mod files, {(DateTime.Now - t0).TotalSeconds:0.0} s, {found.Count(x => x.Finding.Severity == Severity.Warning)} conflicts, {found.Count(x => x.Finding.Severity == Severity.Info)} overlaps/info, {c.Found.Count(x => x.Title == "The same mod installed twice")} duplicates, 7-Zip needed={c.Last?.NeedsSevenZip}");
        foreach (var x in found.Take(12)) Console.WriteLine("  " + string.Format(x.Finding.Text, x.Finding.Args) + $" [{x.Files.Count} files]");
        foreach (var d in c.Found.Where(x => x.Title == "The same mod installed twice").Take(6)) Console.WriteLine("  duplicate: " + d.Raw);
        var t1 = DateTime.Now;
        new ConflictCheck { Offline = true }.Check(mods, g, docs).ToList();
        Console.WriteLine($"REAL conflicts rerun (cache): {(DateTime.Now - t1).TotalSeconds:0.00} s");
    }
}
