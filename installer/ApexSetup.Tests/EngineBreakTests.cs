using System.Diagnostics;
using ApexSetup;

// The install engine in the situations a player's PC brings: another renderer chosen, a file of the player's in the place of
// one of the launcher's, two games on one Documents folder, a file held a moment, a change cut off half way.
static class EngineBreakTests
{
    sealed class Bench : IDisposable
    {
        public readonly string Root = Path.Combine(Path.GetTempPath(), "EngineBreak-" + Guid.NewGuid().ToString("N")[..8]);
        public readonly string Docs;
        public readonly Game G;
        public readonly FakeSource Src;
        public Bench(string? at = null)
        {
            if (at is not null) Root = at;
            Docs = Path.Combine(Root, "Docs");
            Directory.CreateDirectory(Docs);
            G = NewGame("The Sims 3");
            Src = new FakeSource(Path.Combine(Root, "payload"));
        }
        public Game NewGame(string name)
        {
            var bin = Path.Combine(Root, name, "Game", "Bin");
            Directory.CreateDirectory(bin);
            if (!File.Exists(Path.Combine(bin, "TS3W.exe"))) File.WriteAllText(Path.Combine(bin, "TS3W.exe"), "exe");
            return new Game(Path.Combine(Root, name), bin, "TS3W.exe", Edition.Steam, "1.67.2");
        }
        public string B(string rel) => Path.Combine(G.Bin, rel);
        public string Options => Path.Combine(Docs, "Options.ini");
        public void Install(params string[] c) => Engine.InstallAsync(G, c, Src, null, Docs).GetAwaiter().GetResult();
        public void Dispose() { try { Directory.Delete(Root, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { } }
    }
    static string Read(string p) => File.Exists(p) ? File.ReadAllText(p) : "<missing>";

    // a dll whose version resource names it an ASI loader: this program's own library with the product's name changed in place
    static void MakeLoader(string to)
    {
        var data = File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "ApexSetup.Core.dll"));
        var (from, name) = (System.Text.Encoding.Unicode.GetBytes("ApexSetup.Core"), System.Text.Encoding.Unicode.GetBytes("ASI Loader    "));
        for (var i = data.AsSpan().IndexOf(from); i >= 0; i = data.AsSpan().IndexOf(from)) name.CopyTo(data, i);
        File.WriteAllBytes(to, data);
    }

    // this program started again by a check below, to be ended half way: it does that one thing and none of the tests
    public static bool AsChild()
    {
        if (Environment.GetEnvironmentVariable("ENGINE_BREAK_COPY") is { Length: > 0 } copy) { Fs.Copy(Path.Combine(copy, "new.bin"), Path.Combine(copy, "old.bin")); return true; }
        if (Environment.GetEnvironmentVariable("ENGINE_BREAK_CUT") is { Length: > 0 } cut)
        {
            var b = new Bench(cut);
            Games.IsRunning = () => false;
            Engine.Placed = p => { if (p.EndsWith("NvRemixBridge.exe")) Process.GetCurrentProcess().Kill(); };
            b.Install(Components.Loader, Components.Apex, Components.Bridge);
            return true;
        }
        return false;
    }

    public static void Run(Action<bool, string> check)
    {
        var (running, placed, off) = (Games.IsRunning, Engine.Placed, Engine.FrameGenOff);
        Games.IsRunning = () => false;
        Engine.FrameGenOff = _ => (null, null);
        try
        {
            foreach (var (name, t) in new (string, Action<Action<bool, string>>)[] { ("left out", LeftOut), ("renderer", Renderer), ("foreign", Foreign), ("shared", Shared), ("held", Held), ("cut", CutOff), ("taken", Taken), ("gone", Gone), ("moved", Moved), ("aside", Aside), ("kit", Kit), ("read", Unread), ("half", Half) })
                try { t(check); } catch (Exception e) { check(false, $"engine break {name}: " + e); }
        }
        finally { (Games.IsRunning, Engine.Placed, Engine.FrameGenOff) = (running, placed, off); }
    }

    // from the bridge to DXVK and back to the game's own Direct3D 9, as Apply does it
    static void Renderer(Action<bool, string> check)
    {
        using (var b = new Bench())
        {
            File.WriteAllText(b.Options, "card=real\nvolume=1\n");
            b.Install(Components.Apex, Components.Bridge);
            File.WriteAllText(b.Options, "card=gtx580\nvolume=5\n"); // (the game saw another card, and the player changed the volume since)
            var threw = false;
            try { Engine.InstallAsync(b.G, [Components.Dxvk], new Offline(), null, b.Docs, remove: [Components.Bridge]).GetAwaiter().GetResult(); } catch (HttpRequestException) { threw = true; }
            check(threw && Scan.Run(b.G, b.Docs).Layer == Layer.Bridge && File.Exists(b.B(@".trex\NvRemixBridge.exe")), "renderer: a download that fails leaves the renderer in use in place");
            Engine.InstallAsync(b.G, [Components.Dxvk], b.Src, null, b.Docs, remove: [Components.Bridge]).GetAwaiter().GetResult();
            check(Scan.Run(b.G, b.Docs).Layer == Layer.Dxvk && !Directory.Exists(b.B(".trex")), "renderer: the bridge makes way for DXVK");
            check(Read(b.Options) == "card=gtx580\nvolume=5\n", "renderer: from the bridge to DXVK the game's options stay as they are | " + Read(b.Options).Replace("\n", " "));
            Engine.Remove(b.G, Components.Dxvk, b.Docs);
            check(Read(b.Options) == "card=real\nvolume=1\n", "renderer: back on the game's own Direct3D 9 the first copy of the options comes back | " + Read(b.Options).Replace("\n", " "));
        }
        // a game whose ASI loader is named d3d9.dll: a renderer takes that name, and the launcher's loader stands in meanwhile
        foreach (var through in new[] { false, true })
            using (var b = new Bench())
            {
                MakeLoader(b.B("d3d9.dll"));
                check(Engine.NeedsLoader(Scan.Run(b.G, b.Docs), true), "renderer: an ASI loader named d3d9.dll is found, and a renderer needs another");
                b.Install(Components.Loader, Components.Apex, Components.Bridge);
                MakeLoader(b.B("wininet.dll")); // (the test release's loader has no version of its own)
                var c = Components.Bridge;
                if (through)
                {
                    Engine.InstallAsync(b.G, [Components.Dxvk], b.Src, null, b.Docs, remove: [Components.Bridge]).GetAwaiter().GetResult();
                    check(Scan.Loaders(b.G.Bin).SequenceEqual(["wininet.dll"]), "renderer: from the bridge to DXVK the ASI loader stays | " + string.Join(", ", Scan.Loaders(b.G.Bin)));
                    c = Components.Dxvk;
                }
                Engine.Remove(b.G, c, b.Docs);
                check(Scan.Loaders(b.G.Bin).SequenceEqual(["d3d9.dll"]), "renderer: with the renderer removed only the player's own ASI loader is left | " + string.Join(", ", Scan.Loaders(b.G.Bin)));
            }
    }

    // the downloads of some mods fail, the others come
    sealed class Without(ISource rest, params string[] fail) : ISource
    {
        public Task<(List<(string Src, string Dest)> Files, string Version)> FetchAsync(string c, Game g, string docs, CancellationToken ct) =>
            fail.Contains(c) ? throw new HttpRequestException("no answer") : rest.FetchAsync(c, g, docs, ct);
    }

    static void LeftOut(Action<bool, string> check)
    {
        System.Collections.Concurrent.ConcurrentDictionary<string, Exception> left = new();
        string[] first = [Components.Loader, Components.Apex, Components.Bridge, Components.Modernization, Components.RestartHost];
        string? Try(Bench b, string[] list, params string[] fail)
        {
            left.Clear();
            try { Engine.InstallAsync(b.G, list, new Without(b.Src, fail), null, b.Docs, leftOut: left).GetAwaiter().GetResult(); return null; }
            catch (Exception e) { return e.Message; }
        }
        using (var b = new Bench())
        {
            check(Try(b, first, Components.Modernization) is null && left.Keys.SequenceEqual([Components.Modernization]) && left[Components.Modernization] is HttpRequestException,
                "left out: another author's mod that does not download does not stop the install, and the reason is kept");
            var s = Scan.Run(b.G, b.Docs);
            check(s.ApexVersion is not null && s.Layer == Layer.Bridge && s.RestartHost && s.Installed(Components.Modernization) is null && !s.Ts3Native && Verify.Files(b.G, s with { Loader = "wininet.dll" }, null, b.Docs).Count == 0,
                "left out: everything else is installed whole, and nothing is missed");
            check(Try(b, [Components.Modernization]) is null && left.IsEmpty && Scan.Run(b.G, b.Docs).Ts3Native, "left out: Try again installs that mod alone");
        }
        using (var b = new Bench())
        {
            check(Try(b, first, Components.Apex) == "no answer" && !File.Exists(b.B("ApexRadiance.asi")) && !File.Exists(b.B("d3d9.dll")), "left out: without Apex Radiance nothing is installed");
            check(Try(b, [Components.Loader, Components.S3ss], Components.S3ss) == "no answer" && Scan.Run(b.G, b.Docs).Installed(Components.Loader) is null, "left out: a mod asked for alone still fails as an error, and the loader does not go in by itself");
            check(Try(b, [Components.S3ss, Components.MonoPatcher], Components.S3ss, Components.MonoPatcher) == "no answer", "left out: when every mod fails, the change fails");
        }
    }

    // a download that fails
    sealed class Offline : ISource
    {
        public Task<(List<(string Src, string Dest)> Files, string Version)> FetchAsync(string component, Game g, string docs, CancellationToken ct) => throw new HttpRequestException("offline");
    }

    // a d3d9.dll the player put over the launcher's since
    static void Foreign(Action<bool, string> check)
    {
        using (var b = new Bench())
        {
            b.Install(Components.Apex, Components.Dxvk);
            File.WriteAllText(b.B("d3d9.dll"), "ReShade 6"); // (its setup writes d3d9.dll)
            var s = Scan.Run(b.G, b.Docs);
            check(s.Layer == Layer.Other && Engine.Preflight(b.G, s, b.Docs, 0, true).Any(c => c.Key.Contains("is moved to Game\\Bin\\Apex Radiance backup")), "foreign d3d9: the player is told it is moved to the backup folder");
            b.Install(Components.Bridge);
            var kept = Directory.GetFiles(Manifest.DirOf(b.G.Bin)).Any(f => Read(f) == "ReShade 6");
            check(kept, "foreign d3d9: over a renderer the launcher put there, it is moved to the backup folder as said");
            Engine.Remove(b.G, Components.Bridge, b.Docs);
            check(Read(b.B("d3d9.dll")) == "ReShade 6", "foreign d3d9: removing the renderer brings it back | " + Read(b.B("d3d9.dll")));
        }
        using (var b = new Bench())
        {
            b.Install(Components.Apex, Components.Dxvk);
            File.WriteAllText(b.B("d3d9.dll"), "ReShade 6");
            Engine.RemoveAll(b.G, b.Docs);
            check(Read(b.B("d3d9.dll")) == "ReShade 6", "foreign d3d9: Uninstall everything leaves the player's own | " + Read(b.B("d3d9.dll")));
        }
        using (var b = new Bench())
        {
            b.Install(Components.Apex, Components.Bridge);
            File.WriteAllText(b.B("d3d9.dll"), "DXVK 2.7 by hand");
            var s = Scan.Run(b.G, b.Docs);
            check(s.Layer == Layer.Dxvk, "foreign d3d9: DXVK put over the bridge by hand is DXVK");
            Engine.Remove(b.G, Components.Dxvk, b.Docs);
            check(Scan.Run(b.G, b.Docs).Layer == Layer.Native, "foreign d3d9: removing that DXVK removes it | " + Read(b.B("d3d9.dll")));
        }
    }

    // Steam and the EA app on one PC, one Documents folder
    static void Shared(Action<bool, string> check)
    {
        using var b = new Bench();
        var ea = b.NewGame("The Sims 3 EA");
        var (data, docsEnv, noDetect) = (Paths.LocalAppData, Environment.GetEnvironmentVariable("APEX_SETUP_DOCUMENTS"), Environment.GetEnvironmentVariable("APEX_LAUNCHER_NO_DETECT"));
        try
        {
            Paths.LocalAppData = Path.Combine(b.Root, "local");
            Environment.SetEnvironmentVariable("APEX_SETUP_DOCUMENTS", b.Docs);
            // (a game installed on this PC would count as one more on that Documents folder)
            Environment.SetEnvironmentVariable("APEX_LAUNCHER_NO_DETECT", "1");
            Games.Remember(b.G);
            Games.Remember(ea);
            var all = new[] { Components.Apex, Components.Modernization, Components.MonoPatcher, Components.RestartHost };
            b.Install(all);
            Engine.InstallAsync(ea, all, b.Src, null, b.Docs).GetAwaiter().GetResult();
            var fixes = Path.Combine(Scan.Packages(b.Docs), "ts3fixes.package");
            var mono = Path.Combine(Scan.Packages(b.Docs), "MonoPatcher", "ld_MonoPatcher.package");
            foreach (var c in all.Reverse()) Engine.Remove(ea, c, b.Docs);
            check(File.Exists(fixes), "two games: Sims 3 Modernization removed from one keeps ts3fixes.package for the other");
            check(!Scan.Run(ea, b.Docs).Modernization && Scan.Run(b.G, b.Docs).Modernization, "two games: that package does not show it installed in the one it was removed from");
            check(File.Exists(mono), "two games: MonoPatcher removed from one keeps its package for the other");
            check(Scan.Run(b.G, b.Docs).RestartHost, "two games: TS3Wrap removed from one stays on in the other");
            Engine.RemoveAll(b.G, b.Docs);
            check(!File.Exists(fixes) && !File.Exists(mono) && !Scan.Run(b.G, b.Docs).RestartHost, "two games: gone with the last one");
        }
        finally
        {
            Paths.LocalAppData = data;
            Environment.SetEnvironmentVariable("APEX_SETUP_DOCUMENTS", docsEnv);
            Environment.SetEnvironmentVariable("APEX_LAUNCHER_NO_DETECT", noDetect);
        }
    }

    // a file held a moment by an antivirus scan
    static void Held(Action<bool, string> check)
    {
        using (var b = new Bench())
        {
            var done = false;
            Engine.Placed = p =>
            {
                if (done || Directory.GetFiles(RestorePoints.RootOf(b.G.Bin), "point.json", SearchOption.AllDirectories) is not [var json, ..]) return;
                done = true;
                var f = new FileStream(json, FileMode.Open, FileAccess.Read, FileShare.Read);
                _ = Task.Run(async () => { await Task.Delay(700); f.Dispose(); });
            };
            string? error = null;
            try { b.Install(Components.Loader, Components.Apex, Components.Bridge); } catch (Exception e) { error = e.GetType().Name + ": " + e.Message; }
            Engine.Placed = _ => { };
            check(done && error is null, "held: the restore point's own list held for 0.7 s does not end the install | " + error);
        }
        using (var b = new Bench())
        {
            File.WriteAllText(b.B("ApexRadiance.asi"), "apex 3.0.0");
            b.Install(Components.Loader, Components.Apex, Components.Bridge);
            var f = new FileStream(b.B("ApexRadiance.asi"), FileMode.Open, FileAccess.Read, FileShare.Read);
            _ = Task.Run(async () => { await Task.Delay(700); f.Dispose(); });
            var left = RestorePoints.Restore(b.G.Bin, RestorePoints.List(b.G.Bin)[0], b.Docs);
            check(left.Count == 0 && Read(b.B("ApexRadiance.asi")) == "apex 3.0.0", "held: a file held for 0.7 s is still put back by a restore | " + string.Join(", ", left.Select(Path.GetFileName)));
        }
    }

    // the launcher ended in the middle of an install (a power cut, Task Manager)
    static void CutOff(Action<bool, string> check)
    {
        using var b = new Bench();
        File.WriteAllText(b.B("d3d9.dll"), "ReShade 6");
        var p = Process.Start(new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = false, Environment = { ["ENGINE_BREAK_CUT"] = b.Root } })!;
        p.WaitForExit(60000);
        check(Read(b.B(@".trex\NvRemixBridge.exe")) == "server" && Read(b.B("d3d9.dll")).StartsWith("bridge"), "cut off: the install stopped in the middle of the bridge");
        check(Manifest.Load(b.G.Bin).Files.Any(f => f.Path.EndsWith("d3d9.dll") && f.Backup is not null), "cut off: the player's d3d9.dll set aside is in the record");
        b.Install(Components.Loader, Components.Apex, Components.Bridge); // (the player installs again)
        Engine.Remove(b.G, Components.Bridge, b.Docs);
        check(Read(b.B("d3d9.dll")) == "ReShade 6" && !Directory.Exists(b.B(".trex")) && !Directory.Exists(b.B("licenses")) && !File.Exists(b.B("bridge.conf")),
            "cut off: installed again and removed, the player's d3d9.dll is back and nothing of the bridge is left | " + string.Join(", ", Directory.GetFileSystemEntries(b.G.Bin).Select(Path.GetFileName)));
    }

    // an antivirus takes the first component's file while the next one is copied
    static void Taken(Action<bool, string> check)
    {
        using var b = new Bench();
        Engine.Placed = p => { if (p.EndsWith("Sims3SettingsSetter.asi")) File.Delete(b.B("ApexRadiance.asi")); };
        string? said = null;
        try { b.Install(Components.Loader, Components.Apex, Components.S3ss); } catch (SetupException e) { said = string.Join(" ", e.Args); }
        finally { Engine.Placed = _ => { }; }
        check(said?.Contains("ApexRadiance.asi") == true, "taken: a file gone before the install ends is told, not \"All installed\" | " + said);
    }

    // an antivirus took a file after the install
    static void Gone(Action<bool, string> check)
    {
        foreach (var (c, file) in new[] { (Components.Bridge, "d3d9.dll"), (Components.Dxvk, "d3d9.dll"), (Components.S3ss, "Sims3SettingsSetter.asi"), (Components.MonoPatcher, "MonoPatcher.asi"), (Components.Modernization, "ts3native.asi"), (Components.RestartHost, "ts3wrap.exe") })
        {
            using var b = new Bench();
            b.Install(Components.Loader, Components.Apex, c);
            State Now() => Scan.Run(b.G, b.Docs) with { Loader = "wininet.dll" };
            check(Verify.Files(b.G, Now(), null).Count == 0, "gone: a sound install says nothing (" + c + ")");
            File.Delete(b.B(file));
            check(Verify.Files(b.G, Now(), null) is [var f] && f.Args[0] == file, $"gone: {file} of {c} taken away is said by Check installation");
            b.Install([.. Verify.ToRepair(b.G, Now())]);
            check(File.Exists(b.B(file)) && Verify.Files(b.G, Now(), null).Count == 0, $"gone: Repair brings {file} back");
        }
        using (var b = new Bench())
        {
            b.Install(Components.Loader, Components.Apex, Components.Bridge, Components.S3ss);
            Engine.Remove(b.G, Components.S3ss, b.Docs);
            Engine.Remove(b.G, Components.Bridge, b.Docs);
            var s = Scan.Run(b.G, b.Docs) with { Loader = "wininet.dll" };
            check(Verify.Files(b.G, s, null).Count == 0 && Verify.ToRepair(b.G, s).Count == 0, "gone: what the player removed is neither missing nor installed again");
        }
        using (var b = new Bench())
        {
            b.Install(Components.Loader, Components.Apex, Components.RestartHost);
            State Now() => Scan.Run(b.G, b.Docs) with { Loader = "wininet.dll" };
            File.Delete(b.B("ts3wrap.exe"));
            check(Verify.Files(b.G, Now(), null, b.Docs) is [_] && Verify.ToRepair(b.G, Now(), b.Docs) is [Components.RestartHost], "gone: ts3wrap.exe taken away is said, and Repair installs it");
            File.WriteAllText(Engine.ApexToml(b.Docs), Engine.WithRestartHost(File.ReadAllText(Engine.ApexToml(b.Docs)), false));
            check(Verify.Files(b.G, Now(), null, b.Docs).Count == 0 && Verify.ToRepair(b.G, Now(), b.Docs).Count == 0, "gone: turned off in Apex Radiance's menu, it is neither missed nor turned on again");
        }
    }

    // the game's folder moved (Steam's Move install folder), Apex Radiance copied in by hand and the rest by the launcher
    static void Moved(Action<bool, string> check)
    {
        using var b = new Bench();
        File.WriteAllText(b.B("ApexRadiance.asi"), "apex 3.1.1");
        File.WriteAllText(b.B("d3d9.dll"), "ReShade 6");
        b.Install(Components.Loader, Components.Bridge);
        var to = Path.Combine(b.Root, "Library 2", "The Sims 3");
        Directory.CreateDirectory(Path.GetDirectoryName(to)!);
        Directory.Move(b.G.Root, to);
        var g2 = b.G with { Root = to, Bin = Path.Combine(to, "Game", "Bin") };
        Engine.RemoveAll(g2, b.Docs);
        check(Read(Path.Combine(g2.Bin, "d3d9.dll")) == "ReShade 6" && !Directory.Exists(Path.Combine(g2.Bin, ".trex")) && !File.Exists(Path.Combine(g2.Bin, "wininet.dll")),
            "moved: Uninstall everything after the game moved puts the player's file back | " + string.Join(", ", Directory.GetFileSystemEntries(g2.Bin).Select(Path.GetFileName)));
    }

    // two files of the same name moved to the backup folder, one after the other
    static void Aside(Action<bool, string> check)
    {
        using var b = new Bench();
        Directory.CreateDirectory(b.B("scripts"));
        foreach (var v in new[] { "one", "two" })
        {
            File.WriteAllText(b.B(@"scripts\ApexRadiance.asi"), v);
            Compat.MoveAside(b.G.Bin, @"scripts\ApexRadiance.asi");
        }
        check(Directory.GetFiles(Manifest.DirOf(b.G.Bin)).Select(Read).Order().SequenceEqual(["one", "two"]), "aside: a second file moved aside under the same name does not write over the first");
    }

    // a test fix in the game, then Apex Radiance removed
    static void Kit(Action<bool, string> check)
    {
        using var b = new Bench();
        var data = Paths.LocalAppData;
        try
        {
            Paths.LocalAppData = Path.Combine(b.Root, "local");
            b.Install(Components.Loader, Components.Apex);
            // (the record a test fix leaves: its file in place, the one it replaced kept beside)
            var rec = Kits.RecordDir(b.G.Bin);
            Directory.CreateDirectory(Path.Combine(rec, "files")); Directory.CreateDirectory(Path.Combine(rec, "backup"));
            File.Copy(b.B("ApexRadiance.asi"), Path.Combine(rec, "backup", "0"));
            File.WriteAllText(Path.Combine(rec, "files", "0"), "kit asi");
            File.WriteAllText(b.B("ApexRadiance.asi"), "kit asi");
            File.WriteAllText(Path.Combine(rec, "kit.json"), System.Text.Json.JsonSerializer.Serialize(new KitRecord { KitId = "kit-1-1", Phase = "installed", Files = [new KitBackup { Dest = b.B("ApexRadiance.asi"), Kept = true }] }));
            Engine.RemoveAll(b.G, b.Docs);
            check(!File.Exists(b.B("ApexRadiance.asi")), "kit: Uninstall everything removes Apex Radiance");
            Kits.Remove(b.G.Bin, b.Docs); // (the launcher takes an expired or released test fix out on its own)
            check(!File.Exists(b.B("ApexRadiance.asi")), "kit: the test fix taken out later does not bring it back | " + Read(b.B("ApexRadiance.asi")));
        }
        finally { Paths.LocalAppData = data; }
    }

    // a file of another mod that can't be read when the install checks the settings at its end
    static void Unread(Action<bool, string> check)
    {
        using var b = new Bench();
        File.WriteAllText(b.B("Other.asi"), "other mod");
        Directory.CreateDirectory(Path.Combine(b.Docs, "Mods", "Packages"));
        File.WriteAllText(Path.Combine(b.Docs, "Mods", "Packages", "mod.package"), "mod");
        using var f = new FileStream(b.B("Other.asi"), FileMode.Open, FileAccess.ReadWrite, FileShare.None);
        string? error = null;
        try { b.Install(Components.Loader, Components.Apex); } catch (Exception e) { error = e.GetType().Name + ": " + e.Message; }
        check(error is null && Read(b.B("ApexRadiance.asi")) == "apex 3.1.1", "unread: another mod's file held open does not fail an install that is in place | " + error);
        check(File.Exists(Path.Combine(b.Docs, "Mods", "Resource.cfg")), "unread: the other settings are still fixed at its end");
        // (the window reads the same list at every refresh)
        try { Compat.Check(b.G, Scan.Run(b.G, b.Docs), b.Docs); } catch (Exception e) { error = e.GetType().Name + ": " + e.Message; }
        check(error is null, "unread: Check installation still answers with that file held | " + error);
    }

    // the launcher ended while it copies a file over an older one
    static void Half(Action<bool, string> check)
    {
        using var b = new Bench();
        var (from, to) = (Path.Combine(b.Root, "new.bin"), Path.Combine(b.Root, "old.bin"));
        using (var f = File.Create(from)) { var part = new byte[1 << 20]; Array.Fill(part, (byte)7); for (var i = 0; i < 64; i++) f.Write(part); }
        File.WriteAllText(to, "old");
        using var p = Process.Start(new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute = false, Environment = { ["ENGINE_BREAK_COPY"] = b.Root } })!;
        while (!p.HasExited)
            if (File.Exists(to) && new FileInfo(to).Length != 3 || File.Exists(to + ".apex-tmp")) { p.Kill(); break; }
        p.WaitForExit(60000);
        var now = File.ReadAllBytes(to);
        check(now.Length == 3 || now.Length == 64 << 20 && now[^1] == 7, "half: a copy ended half way leaves the old file or the new one, never a part | " + now.Length + " bytes, ending in " + now.LastOrDefault());
        Fs.Copy(from, to);
        check(new FileInfo(to).Length == 64 << 20 && Directory.GetFiles(b.Root, "*.apex-tmp").Length == 0, "half: done again, the file is whole and the temporary one is gone");
    }
}
