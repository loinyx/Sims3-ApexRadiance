using System.Text.RegularExpressions;

namespace ApexSetup;

public enum Severity { Info, Warning, Error }

// One thing about the player's install that can break or confuse a game start. Text is an English key with {0} arguments
// (the UI translates it); Fix, when there is one, makes it right and is safe to run more than once. Suggest, the plain name
// of a change Apex Radiance recommends in game: its Fix runs only when the player clicks Apply, never with Install.
public sealed record Finding(Severity Severity, string Text, string[] Args, Action? Fix = null, string? Link = null, string? Suggest = null)
{
    public bool CanFix => Fix is not null && Suggest is null;   // run by Install, Repair and Fix settings
    public bool CanApply => Fix is not null && Suggest is not null;
}

// The checks Apex Radiance makes in game (Settings > Compatibility), made before the game starts, plus the install
// mistakes the mods' own guides describe.
public static class Compat
{
    public const string S3ppWaitSuggest = "Turn off ShortWaitSpin";
    const string ModernizationPlayers = "https://github.com/rodneypantonial/sims3-modernization/blob/main/docs/PLAYERS.md";
    const string ModernizationCompat = "https://github.com/rodneypantonial/sims3-modernization/blob/main/docs/COMPATIBILITY.md";

    public static List<Finding> Check(Game g, State s, string? docs = null)
    {
        docs ??= Scan.DocumentsFor(g);
        var f = new List<Finding>();
        var bin = g.Bin;
        string B(string n) => Path.Combine(bin, n);
        var mods = Path.Combine(docs, "Mods");
        var packages = Directory.Exists(mods)
            ? Directory.EnumerateFiles(mods, "*.package", new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true }).Select(p => Path.GetRelativePath(mods, p)).ToList()
            : new List<string>();

        // leftovers that load Apex twice (README: remove S3SSApex.asi); moved to the backup folder
        foreach (var rel in new[] { "S3SSApex.asi", @"scripts\ApexRadiance.asi", @"plugins\ApexRadiance.asi" })
            if (File.Exists(B(rel)))
                f.Add(new(Severity.Error, "{0} in Game\\Bin loads a second copy of Apex Radiance.", new[] { rel }, () => MoveAside(bin, rel)));

        // an old build with Apex inside S3SS (framework/s3ss_detect.cpp): while it loads, Apex stays off
        var combined = false;
        foreach (var asi in new[] { "", "scripts", "plugins" }.Where(d => Directory.Exists(B(d))).SelectMany(d => Directory.EnumerateFiles(B(d), "*.asi")))
        {
            var name = Path.GetFileName(asi);
            if (name.Equals("ApexRadiance.asi", StringComparison.OrdinalIgnoreCase) || name.Equals("S3SSApex.asi", StringComparison.OrdinalIgnoreCase)) continue;
            var rel = Path.GetRelativePath(bin, asi);
            // the old standalone (S3SSApex.asi under another name): the Apex Edition name without S3SS's two strings, as
            // s3ss_detect.cpp tells them apart; S3SS stays recommended
            bool[] has;
            // (one another program holds open says nothing: the rest is still checked)
            try { has = Scan.ContainsEach(asi, "Apex Edition", "S3SS Log - Started at ", "###S3SSWindow", "Another copy of ApexRadiance.asi is already running"); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); continue; }
            if (has[0] && !(has[1] && has[2]))
                f.Add(new(Severity.Error, "{0} in Game\\Bin loads a second copy of Apex Radiance.", new[] { rel }, () => MoveAside(bin, rel)));
            else if (has[0])
            {
                combined = true;
                f.Add(new(Severity.Error, "{0} is an old build with Apex inside. While it is in Game\\Bin, Apex Radiance stays off. The launcher moves it to the backup folder. If you used it, install the official Sims3SettingsSetter in its place.",
                    new[] { rel }, () => MoveAside(bin, rel)));
            }
            // a renamed ApexRadiance.asi: the copy loaded second stays idle (apex_main.cpp DllMain; its debugger line is in
            // every release since 1.0.0 and not in the combined build); without ApexRadiance.asi it is the copy that runs
            else if (File.Exists(B("ApexRadiance.asi")) && has[3])
                f.Add(new(Severity.Warning, "A second copy of Apex Radiance is in Game\\Bin: {0}. Only one copy can run. Apply moves this one to the backup folder.",
                    new[] { rel }, () => MoveAside(bin, rel), Suggest: "Two copies of the mod"));
        }

        // a mod ASI both in Game\Bin and in the loader's scripts or plugins folder loads twice: the subfolder copy goes
        foreach (var name in new[] { "Sims3SettingsSetter.asi", "MonoPatcher.asi", "ts3native.asi", "Sims3Performance.asi", "TS3Patch.asi" })
            foreach (var rel in new[] { $@"scripts\{name}", $@"plugins\{name}" })
                if (File.Exists(B(name)) && File.Exists(B(rel)))
                    f.Add(new(Severity.Error, "{0} in Game\\Bin is a second copy of {1}. Both load, so the launcher moves this one to the backup folder.", new[] { rel, name }, () => MoveAside(bin, rel)));

        // two loaders load every mod twice: keep the first (wininet.dll, as the mods' guides name it)
        var loaders = Scan.Loaders(bin);
        if (loaders.Count > 1)
            f.Add(new(Severity.Error, "Two ASI loaders are in the game folder: {0}. Every ASI mod loads twice, so the launcher keeps {1} and moves the others to the backup folder.", new[] { string.Join(", ", loaders), loaders[0] },
                () => { foreach (var l in loaders.Skip(1)) MoveAside(bin, l); }));

        if (s.Ts3NativeWrongBuild && !g.ModernizationSupported)
            f.Add(new(Severity.Error, "Sims 3 Modernization has no build for this game version ({0}), so its ts3native does nothing. Turn it off in Components.",
                new[] { g.Version }, Link: ModernizationPlayers));
        else if (s.Ts3NativeWrongBuild)
            f.Add(new(Severity.Error, "Sims 3 Modernization's ts3native is for the other edition of the game. It does nothing here. Turn it on in Components to install the right one.",
                Array.Empty<string>(), Link: ModernizationPlayers));

        // packages are only read through Mods\Resource.cfg: count the ones the cfg Setup writes would read
        var cfg = Path.Combine(mods, "Resource.cfg");
        if (!File.Exists(cfg) && packages.Count(p => CfgReads(Engine.ResourceCfg, p)) is var reads and > 0)
            f.Add(new(Severity.Error, "The game loads none of your {0} packages. The Mods folder has no Resource.cfg, the file that tells the game to read it.", new[] { reads.ToString() },
                () => Engine.EnsureResourceCfg(docs)));
        // Setup's own packages (ts3fixes, MonoPatcher's subfolder) under a Resource.cfg that does not reach them. The Packages
        // lines go in under their own Priority (else they take the one the player's file ends with); a package they would
        // not reach either (4 folders deep, loose in Mods) is told to move: a fix that changes nothing would stay forever
        static string WithPackages(string t) => Engine.ResourceCfg.Split("\r\n").Skip(1).Where(l => l != "" && !t.Contains(l, StringComparison.OrdinalIgnoreCase)).ToList() is { Count: > 0 } add
            ? t.TrimEnd() + "\r\n" + string.Concat(add.Prepend(Engine.ResourceCfg.Split("\r\n")[0]).Select(l => l + "\r\n")) : t;
        if (File.Exists(cfg) && File.ReadAllText(cfg) is var cfgText)
            foreach (var p in packages.Where(p => (Path.GetFileName(p).Equals("ts3fixes.package", StringComparison.OrdinalIgnoreCase)
                                                   || Path.GetFileName(p).StartsWith("ld_MonoPatcher", StringComparison.OrdinalIgnoreCase)) && !CfgReads(cfgText, p)))
                f.Add(CfgReads(WithPackages(cfgText), p)
                    ? new(Severity.Warning, "The game does not load {0}. Mods\\Resource.cfg does not include its folder. The launcher adds the Packages folder lines (a copy is kept as Resource.cfg.apex-backup).",
                        new[] { p }, () => Rewrite(cfg, WithPackages))
                    : new(Severity.Warning, "The game does not load {0}. Mods\\Resource.cfg does not include its folder. Move it to Mods\\Packages.", new[] { p }));

        // script mods built for the other edition (sims3-modernization's EA app notes)
        // by version, not edition: Origin 1.69.43 takes the 1.69 builds too
        var v169 = g.Version.StartsWith("1.69");
        string other = v169 ? "steam" : "1.69";
        foreach (var p in packages.Where(p => (p.Contains("simler90", StringComparison.OrdinalIgnoreCase) || p.Contains("XCAS", StringComparison.OrdinalIgnoreCase))
                                              && p.Contains(other, StringComparison.OrdinalIgnoreCase)))
            f.Add(new(Severity.Warning, "{0} is for the other edition of the game. It makes the game show “unofficial game modification”. Use the {1} build.",
                new[] { p, v169 ? "1.69" : "Steam" }, Link: ModernizationPlayers));
        if (g.Edition == Edition.EA && packages.Any(p => Path.GetFileName(p).StartsWith("NRaas_ErrorTrap", StringComparison.OrdinalIgnoreCase)))
            f.Add(new(Severity.Warning, "No build of NRaas ErrorTrap is known to work on EA app 1.69.47.", Array.Empty<string>(), Link: ModernizationPlayers));

        // mods that reach the same game code as Sims 3 Modernization (its static scan; not known to break anything)
        if (s.Modernization)
            foreach (var p in packages.Where(p => Path.GetFileName(p) is "Buzz_MoarInteractions.package" or "Overrides.package"))
                f.Add(new(Severity.Info, "{0} and Sims 3 Modernization change the same game code. They were not tested together.", new[] { p }, Link: ModernizationCompat));

        // Smooth Patch's legacy ASI patches the same SleepEx wrapper as S3SS's Smooth Patch (sims3-modernization fixes.json)
        if (Scan.FindAsi(bin, "TS3Patch.asi") is { } ts3patch && s.S3ss)
        {
            var rel = Path.GetRelativePath(bin, ts3patch);
            var txt = Path.ChangeExtension(rel, ".txt");
            f.Add(new(Severity.Error, "Two Smooth Patches change the same game code. Sims3SettingsSetter already has one, so the launcher moves TS3Patch.asi to the backup folder.",
                Array.Empty<string>(), () => { MoveAside(bin, rel); if (File.Exists(B(txt))) MoveAside(bin, txt); }));
        }
        // two core mods that replace the same game module
        if (packages.Any(p => Path.GetFileName(p).StartsWith("simler90GameplayCoreMod", StringComparison.OrdinalIgnoreCase))
            && packages.Any(p => Path.GetFileName(p).Contains("StoryProgression", StringComparison.OrdinalIgnoreCase)))
            f.Add(new(Severity.Warning, "simler90's Gameplay Core Mod and NRaas StoryProgression replace the same game code. Keep one of them.", Array.Empty<string>(), Link: ModernizationCompat));
        // MonoPatcher needs a loader for its ASI, and the Microsoft Visual C++ x86 runtime
        if (s.MonoPatcher && !File.Exists(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.SystemX86), "vcruntime140.dll")))
            f.Add(new(Severity.Warning, "MonoPatcher needs the Microsoft Visual C++ Redistributable (x86). It is not installed. Install it, then check again.", Array.Empty<string>(),
                Link: "https://aka.ms/vs/17/release/vc_redist.x86.exe"));
        // its ASI without its package (the player's own copy, which the launcher left in place of its own, was turned off or deleted)
        if (s.MonoPatcher && !packages.Any(p => Path.GetFileName(p).StartsWith("ld_MonoPatcher", StringComparison.OrdinalIgnoreCase)))
            f.Add(new(Severity.Warning, "MonoPatcher's package is not in the Mods folder, so script mods that need MonoPatcher don't work. Use Repair or remove to put it back.", Array.Empty<string>()));

        // Sims3Performance's ShortWaitSpin patches the same wait imports as S3SS's AdaptiveWait (sims3-modernization docs/69);
        // its ThreadStackDiet composes with ts3native's [ThreadStack]. Another mod's file: changed on Apply, or by Install when
        // it installs Sims3Performance (Engine.InstallAsync), never by Play's automatic fixes
        var s3pp = Scan.FindAsi(bin, "Sims3Performance.asi");
        var s3ppIni = Path.ChangeExtension(s3pp ?? "", ".ini");
        if (s3pp is not null && s.S3ss && File.Exists(s3ppIni)
            && Values(File.ReadAllText(s3ppIni), "Patches", "ShortWaitSpin").Any(v => int.TryParse(v, out var n) && n > 0))
            f.Add(new(Severity.Warning, "ShortWaitSpin in Sims3Performance and AdaptiveWait in Sims3SettingsSetter change the same game calls. Apply sets ShortWaitSpin to 0 and keeps a copy as Sims3Performance.ini.apex-backup.",
                Array.Empty<string>(), () => Rewrite(s3ppIni, t => Set(t, "Patches", new[] { "ShortWaitSpin" }, v => v != "0", "0")), Suggest: S3ppWaitSuggest));
        TextLookupsConflict(f, s, bin, docs, packages, s3pp, s3ppIni);

        var bridge = s.Layer == Layer.Bridge;
        // S3SS uncompressed textures stutter under the bridge (framework/s3ss_textures.cpp)
        var toml = Scan.SetterFile(docs);
        string[] texSections = { "patches.UncompressedLotTexturesPatch", "patches.UncompressedSimTexturesPatch" };
        if (bridge && s.S3ss && File.Exists(toml) && texSections.Any(sec => Values(File.ReadAllText(toml), sec, "enabled").Contains("true")))
            f.Add(new(Severity.Warning, "Sims3SettingsSetter's uncompressed textures stutter under the RTX Remix bridge. The launcher turns them off (a copy is kept as S3SS.toml.apex-backup).",
                Array.Empty<string>(), () => Rewrite(toml, t => texSections.Aggregate(t, (x, sec) => Set(x, sec, new[] { "enabled" }, v => v == "true", "false")))));

        if (bridge)
        {
            // the bridge's client must attach to this game's exe
            foreach (var conf in new[] { B("bridge.conf"), B(@".trex\bridge.conf") })
                if (File.Exists(conf) && TargetProcess(conf) is { } target && !target.Equals(g.Exe, StringComparison.OrdinalIgnoreCase))
                    f.Add(new(Severity.Error, "The RTX Remix bridge cannot start. {0} sets client.targetProcess = {1}, but this game is {2}.",
                        new[] { Path.GetRelativePath(bin, conf), target, g.Exe }, () => Engine.SetTargetProcess(conf, g.Exe)));
            // dxvk.conf next to the bridge: DXVK's TS3 profile (else Options.ini resets) and the Reset fix
            var dxvk = B("dxvk.conf");
            var text = File.Exists(dxvk) ? File.ReadAllText(dxvk) : "";
            var wrong = new List<string>();
            FixDxvk(text, wrong);
            if (wrong.Count > 0)
                f.Add(new(Severity.Warning, "dxvk.conf lacks {0} or has other values. Without them the game resets its graphics options or freezes when you change the resolution with the bridge.",
                    new[] { string.Join(", ", wrong) },
                    () => { if (File.Exists(dxvk)) Rewrite(dxvk, t => FixDxvk(t)); else Fs.Write(dxvk, FixDxvk("")); }));
        }
        Suggestions(f, s, docs, combined);
        // each fix its own restore point, unless the action running it has one open
        return f.Select(x => x.Fix is not { } fix ? x : x with { Fix = () =>
        {
            using var _ = x.Suggest is { } name ? RestorePoints.Begin(bin, "Apply suggestion: {0}", name) : RestorePoints.Begin(bin, "Fix incompatible settings");
            fix();
        } }).ToList();
    }

    // Faster text lookups (features/string_table_index.cpp) on in ApexRadiance.toml while another mod changes the same game
    // code: it stays off in game. Read only (the other mod's files are never changed); one finding, the first cause found:
    // CCStringMerge's package, Sims3Performance.ini with LocalizedStringCache or StblBucketLayoutTuning on (a missing ini or
    // key is on, as the mod's own ini says), else the module the last game's stand-down named (ApexRadiance_LOG.txt) while
    // that file is still in Game\Bin (a stale line about a mod already removed shows nothing)
    static void TextLookupsConflict(List<Finding> f, State s, string bin, string docs, List<string> packages, string? s3pp, string s3ppIni)
    {
        var toml = Engine.ApexToml(docs);
        if (s.ApexVersion is null || !File.Exists(toml) || Values(File.ReadAllText(toml), "patches.StringTableIndex", "enabled").LastOrDefault() != "true") return;
        const string merged = "CCStringMerge_Strings.package";
        if (packages.Any(p => p.Equals(Path.Combine("Packages", merged), StringComparison.OrdinalIgnoreCase)))
        {
            f.Add(new(Severity.Warning, "Faster text lookups is off while {0} is in Mods\\Packages. That package already merges the string tables. To use it, remove {0}.", new[] { merged }));
            return;
        }
        if (s3pp is not null)
        {
            var ini = File.Exists(s3ppIni) ? File.ReadAllText(s3ppIni) : "";
            var on = new[] { "LocalizedStringCache", "StblBucketLayoutTuning" }
                .Where(k => !int.TryParse(Values(ini, "Patches", k).LastOrDefault() ?? "1", out var n) || n != 0).ToList();
            if (on.Count > 0)
            {
                f.Add(new(Severity.Warning, "Faster text lookups is off because {0} ({1}) changes the same code. To use it, set {2} in the [Patches] section of {3}, or remove {1}.",
                    new[] { "Sims 3 Performance Patch", Path.GetRelativePath(bin, s3pp), string.Join(" and ", on.Select(k => k + "=0")), Path.GetRelativePath(bin, s3ppIni) }));
                return;
            }
        }
        var log = Path.Combine(Scan.ApexDir(docs), "ApexRadiance_LOG.txt");
        if (File.Exists(log) && StandDownModule(Scan.ReadShared(log)) is { } file && !file.Equals("Sims3Performance.asi", StringComparison.OrdinalIgnoreCase)
            && (Scan.FindAsi(bin, file) ?? (File.Exists(Path.Combine(bin, file)) ? Path.Combine(bin, file) : null)) is { } path)
            f.Add(new(Severity.Warning, "Faster text lookups was off in the last game because {0} changes the same code. To use it, turn off the part of that mod that changes text lookups, or remove {0}.",
                new[] { Path.GetRelativePath(bin, path) }));
    }

    // the module file the last string table index stand-down in an Apex log names (string_table_index_culprit.h Describe:
    // "changed [likely ]by <name> (<file>)" or "changed [likely ]by <file>"), null when none
    public static string? StandDownModule(string log) =>
        Regex.Matches(log, @"\[StringTableIndex\] Off: [^\r\n]*? was changed (?:likely )?by (?:[^\r\n(]*\(([^()\r\n]+\.(?:asi|dll))\)|([^()\r\n]+?\.(?:asi|dll)))\.", RegexOptions.IgnoreCase)
            .LastOrDefault() is { } m ? (m.Groups[1].Success ? m.Groups[1].Value : m.Groups[2].Value) : null;

    // What Apex Radiance recommends in game (apex_gui.cpp: Overview, Compatibility, Attention), in its words where they fit.
    // Only files that exist are read; a value Setup cannot read is reported and its file left as it is. Apex makes them only
    // while it runs: none without ApexRadiance.asi
    static void Suggestions(List<Finding> f, State s, string docs, bool combined)
    {
        if (s.ApexVersion is null) return;
        // the game's MSAA blocks Apex's Edge Smoothing, Depth Blur, Ambient Occlusion and Water Reflections
        // (apex_gui.cpp GameAaCompatibilityNotice). Apex reads the back buffer; Setup reads Options.ini's edgesmoothing,
        // whose non-zero values are taken as MSAA on (0 seen with no MSAA; the others unverified in game)
        var options = Engine.OptionsIni(docs);
        if (File.Exists(options) && Values(File.ReadAllText(options), "options", "edgesmoothing").LastOrDefault() is { } aa)
        {
            if (!int.TryParse(aa, out var level)) f.Add(Unreadable("Options.ini", "edgesmoothing", aa));
            else if (level != 0 && ApexEffectsBlockedByMsaa(f, Path.Combine(Scan.ApexDir(docs), "ApexRadiance.toml")) is { Count: > 0 } effects)
                f.Add(new(Severity.Warning, "The game's Edge Smoothing stops Apex effects you turned on. Effects stopped: {1}. Apply changes edgesmoothing from {0} to 0 in Options.ini and keeps a copy as Options.ini.apex-backup.",
                    new[] { aa, string.Join(", ", effects) }, () => Rewrite(options, t => Set(t, "options", new[] { "edgesmoothing" }, v => v != "0", "0")),
                    Suggest: "Turn off the game's Edge Smoothing"));
        }
        // the renderer and S3SS Apex recommends (apex_gui.cpp kRecommend*): components, so a pointer to Components only
        if (s.Layer is Layer.Native or Layer.Other)
            f.Add(new(Severity.Info, "Runs the game on Vulkan through the RTX Remix bridge. You get fewer stutters and about 600 MB more free memory for big worlds. If the game has problems with it, or your graphics card can't run it, use DXVK.",
                Array.Empty<string>(), Suggest: "RTX Remix bridge"));
        if (!s.S3ss && !combined)
            f.Add(new(Severity.Info, "Apex Radiance works on its own, but it pairs well with Sims3SettingsSetter by sims3fiend: a frame rate limiter, fewer stutters and many extra game settings.",
                Array.Empty<string>(), Suggest: "Sims3SettingsSetter"));
        if (s.Layer == Layer.Dxvk)
            f.Add(new(Severity.Info, "Moves DXVK into its own 64-bit process: the game keeps about 600 MB more free memory for long sessions and big worlds.",
                Array.Empty<string>(), Suggest: "RTX Remix bridge"));
    }

    // the Apex effects on in ApexRadiance.toml that the game's MSAA blocks; each is on by default, as with no file
    static List<string> ApexEffectsBlockedByMsaa(List<Finding> f, string toml)
    {
        var text = File.Exists(toml) ? File.ReadAllText(toml) : "";
        var on = new List<string>();
        bool Enabled(string patch)
        {
            var v = Values(text, "patches." + patch, "enabled").LastOrDefault() ?? "true";
            if (v is "true" or "false") return v == "true";
            f.Add(Unreadable("ApexRadiance.toml", $"[patches.{patch}] enabled", v));
            return false;
        }
        foreach (var (patch, name) in new[] { ("EdgeSmoothing", "Edge Smoothing"), ("DepthBlur", "Depth Blur"), ("AmbientOcclusion", "Ambient Occlusion") })
            if (Enabled(patch)) on.Add(name);
        // Water Reflections: Night Lighting's reflexoNoLago above 0 (default 1)
        if (Enabled("NightTerrainRelight"))
        {
            var v = Values(text, "patches.NightTerrainRelight", "reflexoNoLago").LastOrDefault() ?? "1";
            if (!double.TryParse(v, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var shore))
                f.Add(Unreadable("ApexRadiance.toml", "reflexoNoLago", v));
            else if (shore > 0) on.Add("Water Reflections");
        }
        return on;
    }

    static Finding Unreadable(string file, string key, string value) =>
        new(Severity.Warning, "{0} has {1} = {2}, which the launcher can't read, so it leaves the file as it is.", new[] { file, key, value });

    // native/remix-bridge/conf/dxvk.conf
    static readonly Dictionary<string, string> BridgeDxvk = new()
    {
        ["d3d9.customVendorId"] = "10de", ["d3d9.customDeviceId"] = "1080", // no customDeviceDesc: the game logs the real card's name
        ["d3d9.countLosableResources"] = "False",
    };

    // dxvk.conf with the bridge keys set in its global part (before the first [exe] section, which the bridge server
    // does not read): wrong values replaced in place, missing keys added at the top; wrong gets the keys that were off
    public static string FixDxvk(string text, List<string>? wrong = null)
    {
        int g = Regex.Match(text, @"(?m)^[ \t]*\[") is { Success: true } m ? m.Index : text.Length;
        var head = text[..g];
        var add = "";
        foreach (var (key, value) in BridgeDxvk)
        {
            var re = new Regex($@"(?mi)^([ \t]*{Regex.Escape(key)}[ \t]*=[ \t]*)([^\r\n]*?)([ \t]*)(?=\r?$)");
            var ms = re.Matches(head);
            if (ms.Count == 0) add += $"{key} = {value}\r\n";
            else if (ms.All(x => x.Groups[2].Value.Equals(value, StringComparison.OrdinalIgnoreCase))) continue;
            else head = re.Replace(head, x => x.Groups[1].Value + value + x.Groups[3].Value);
            wrong?.Add(key);
        }
        return add + head + text[g..];
    }

    // Mods\Resource.cfg reads that package (path relative to Mods) through one of its PackedFile patterns
    public static bool CfgReads(string cfg, string rel) =>
        Regex.Matches(cfg, @"(?mi)^\s*PackedFile\s+(\S+)").Any(m => Regex.IsMatch(rel.Replace('\\', '/'),
            "^" + Regex.Escape(m.Groups[1].Value.Replace('\\', '/')).Replace(@"\*", "[^/]*").Replace(@"\?", "[^/]") + "$", RegexOptions.IgnoreCase));

    static string? TargetProcess(string conf) =>
        Regex.Match(File.ReadAllText(conf), @"(?m)^\s*client\.targetProcess\s*=\s*(\S+)") is { Success: true } m ? m.Groups[1].Value : null;

    // values of keys inside [section] of an ini/toml text
    public static List<string> Values(string text, string section, params string[] keys)
    {
        var list = new List<string>();
        Walk(text, section, keys, (_, v) => list.Add(v));
        return list;
    }

    // the text with those keys of [section] set to value where match says so; every other byte stays (as Apex's TurnOff)
    public static string Set(string text, string section, string[] keys, Func<string, bool> match, string value)
    {
        var spans = new List<(int At, int Len)>();
        Walk(text, section, keys, (at, v) => { if (match(v)) spans.Add((at, v.Length)); });
        foreach (var (at, len) in spans.OrderByDescending(x => x.At)) text = text.Remove(at, len).Insert(at, value);
        return text;
    }

    static void Walk(string text, string section, string[] keys, Action<int, string> found)
    {
        bool inSection = false;
        int at = 0;
        while (at <= text.Length)
        {
            int end = text.IndexOf('\n', at);
            if (end < 0) end = text.Length;
            var line = text[at..end].TrimEnd('\r');
            var trimmed = line.Trim();
            // without case, as Apex's ForPatchKey (SameText)
            if (trimmed.StartsWith('[')) inSection = trimmed.IndexOf(']') is var c and > 0 && trimmed[1..c].Trim().Equals(section, StringComparison.OrdinalIgnoreCase);
            else if (inSection && !trimmed.StartsWith('#') && !trimmed.StartsWith(';') && line.IndexOf('=') is var eq and > 0
                     && keys.Contains(line[..eq].Trim(), StringComparer.OrdinalIgnoreCase))
            {
                int v = eq + 1;
                while (v < line.Length && line[v] is ' ' or '\t') v++;
                int ve = v;
                while (ve < line.Length && line[ve] is not (' ' or '\t' or ';' or '#')) ve++;
                found(at + v, line[v..ve]);
            }
            at = end + 1;
        }
    }

    // a copy first, then the new text through a temporary file (as Apex does), so a failed write never leaves half a file
    static void Rewrite(string file, Func<string, string> change)
    {
        var text = File.ReadAllText(file);
        var changed = change(text);
        if (changed == text) return;
        var attributes = File.GetAttributes(file); // (kept: a player's read-only Options.ini stays read-only)
        foreach (var x in new[] { file, file + ".apex-backup" }) // a read-only file (or its copy from an earlier run) would block the copy and the move
            Fs.ClearReadOnly(x);
        Fs.Copy(file, file + ".apex-backup");
        Fs.Write(file + ".apex-new", changed);
        Fs.Move(file + ".apex-new", file);
        Fs.SetAttributes(file, attributes);
    }

    public static void MoveAside(string bin, string rel)
    {
        var dir = Manifest.DirOf(bin);
        Fs.CreateDir(dir);
        Fs.Move(Path.Combine(bin, rel), Engine.FreeBackup(bin, rel));
    }
}
