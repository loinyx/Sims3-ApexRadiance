using System.IO.Compression;
using System.Text;

namespace ApexSetup;

// "Send logs": every log of the game, Sims 3 Modernization, Apex Radiance and Sims3SettingsSetter in one zip (no saves), with the
// player's user name and PC name replaced, and a prefilled GitHub issue. The player signs in on github.com and drags the zip in.
public static class SendLogs
{
    public const long CapBytes = 24L * 1024 * 1024;   // of the zip, as the relay receives it
    public const long TextTail = 6L * 1024 * 1024;    // a longer log keeps its last 6 MB
    const int TextRatio = 4;                          // logs deflate 8 to 15 times: 4 keeps the estimate on the safe side

    // what a file adds to the zip, estimated high: text deflates (and a log keeps its last 6 MB), pictures and the rest count whole
    public static long Packed(string name, long size) =>
        TextKinds.Contains(Path.GetExtension(name).ToLowerInvariant()) ? Math.Min(size, TextTail) / TextRatio : size;
    // a log (every Item goes in as scrubbed text, its last 6 MB at most)
    public static long Packed(Item i) => Math.Min(i.Size, TextTail) / TextRatio;
    public const int UrlCap = 7000;

    public sealed record Item(string Path, string Name, long Size, DateTime Written);

    // only log and ini files by name; saves, packages and the Mods folder are never matched
    public static List<Item> Collect(string bin, string docs, string launcherLog, string? windowsEvents = null, string? modsInventory = null)
    {
        var found = new List<Item>();
        void Add(string path, string label)
        {
            try { var f = new FileInfo(path); if (f.Exists) found.Add(new Item(f.FullName, label + "/" + f.Name, f.Length, f.LastWriteTime)); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
        void Newest(string dir, string label, int count, string pattern = "*.txt")
        {
            if (!Directory.Exists(dir)) return;
            try { foreach (var f in new DirectoryInfo(dir).EnumerateFiles(pattern).OrderByDescending(f => f.LastWriteTime).Take(count)) Add(f.FullName, label); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
        void Glob(string dir, string label, params string[] patterns)
        {
            if (!Directory.Exists(dir)) return;
            foreach (var p in patterns)
                try { foreach (var f in Directory.EnumerateFiles(dir, p)) Add(f, label); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
        // Game: ScriptError, mod error logs and crash reports in the Documents folder
        Glob(docs, "game", "ScriptError_*.xml", "*_Error_*.xml", "xcpt *.txt", "DeviceConfig.log");
        Glob(Scan.ApexDir(docs), "apex", "*.txt", "*.log", "*.toml");
        // the last sessions' logs and crash reports, each named after its session (apex_log.cpp, crash_report.cpp)
        Newest(Path.Combine(Scan.ApexDir(docs), "Logs"), "apex/Logs", 3);
        Newest(Path.Combine(Scan.ApexDir(docs), "Crashes"), "apex/Crashes", 5);
        Add(Scan.SetterFile(docs), "s3ss");
        // Sims 3 Modernization, Apex Radiance, S3SS and the bridge (Game\Bin)
        Glob(bin, "modernization", "ts3native*.log", "ts3native*.ini", "ts3fixes*.log");
        Glob(bin, "apex", "ApexRadiance_*.txt", "ApexRadiance.toml", "DeviceConfig.log", "NvRemixBridge*.log", "dxvk*.log", "*_d3d9.log");
        Glob(Path.Combine(bin, "Apex Radiance"), "apex", "*.txt", "*.log", "*.toml");
        Glob(bin, "s3ss", "S3SS*.txt", "S3SS*.ini", "Sims3SettingsSetter*.ini", "Sims3SettingsSetter*.log");
        Glob(Path.Combine(bin, ".trex"), "bridge", "*.log", "bridge.conf");
        // RTX Remix (its bridge and runtime logs, the renderer's settings) and DXVK's settings
        Glob(Path.Combine(bin, "rtx-remix", "logs"), "remix", "*.log");
        Glob(Launch.BridgeLogDir(docs), "remix", "*.log"); // (DXVK's, where Game\Bin cannot be written: Launch.SendBridgeLogs)
        Glob(bin, "remix", "bridge.conf", "rtx.conf", "dxvk.conf");
        // every other log the game and its add-ons leave in Game\Bin (Sims3Performance.log, a d3d9 wrapper's), and the game's own settings
        Glob(bin, "game", "*.log");
        Glob(docs, "game", "Options.ini");
        Glob(Path.Combine(docs, "S3SS"), "s3ss", "*.txt", "*.toml");
        Add(launcherLog, "launcher");
        Add(Path.ChangeExtension(launcherLog, ".1.log"), "launcher");
        Add(Path.ChangeExtension(launcherLog, ".2.log"), "launcher");
        // what the launcher moved: merge, split, take-out and put-back logs, the mod hunt, and the folders the game reads
        var data = Path.GetDirectoryName(launcherLog) ?? "";
        Newest(Path.Combine(data, "logs"), "launcher/logs", 10, "*.log");
        Add(Path.Combine(data, "hunt.txt"), "launcher");
        Add(Path.Combine(data, "conflicts.json"), "launcher"); // (the last mods scan: every mod file and what it found)
        Add(Path.Combine(data, SendLogsMods.AtPlay), "mods");
        Add(Path.Combine(docs, "Mods", "Resource.cfg"), "mods");
        if (windowsEvents is not null) Add(windowsEvents, "windows");
        if (modsInventory is not null) Add(modsInventory, "mods");
        return found.GroupBy(i => i.Path, StringComparer.OrdinalIgnoreCase).Select(g => g.First()).OrderByDescending(i => i.Written).ToList();
    }

    // Windows' own record of the game's crashes and freezes and of the graphics driver's faults (CrashEvidence.Windows), as a
    // text file in dir: Apex Radiance writes its report only when it is loaded and its filter gets the crash, Windows records
    // each one, with the module and the offset it stopped at. Null when there is none or the file cannot be written.
    public static string? WriteWindowsEvents(string dir, IReadOnlyList<CrashEvidence.WinEvent> events)
    {
        if (events.Count == 0) return null;
        var text = new StringBuilder("Windows event log, the last 30 days: the game's crashes and freezes, and the graphics driver's faults\r\n");
        foreach (var e in events.OrderByDescending(e => e.When))
            text.Append($"{e.When:yyyy-MM-dd HH:mm:ss}  {e.Kind,-5}  {e.Detail}{(e.Module.Length > 0 ? "  module " + e.Module : "")}{(e.Offset.Length > 0 ? "  offset " + e.Offset : "")}\r\n");
        try
        {
            Directory.CreateDirectory(dir);
            var path = Path.Combine(dir, "windows-events.txt");
            File.WriteAllText(path, text.ToString());
            return path;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); return null; }
    }

    // newest first until the cap; the rest is named in the manifest
    public static (List<Item> Kept, List<Item> Dropped) Fit(List<Item> items, long cap = CapBytes)
    {
        var (kept, dropped, total) = (new List<Item>(), new List<Item>(), 0L);
        foreach (var i in items.OrderByDescending(i => i.Written))
        {
            var size = Packed(i);
            if (total + size <= cap) { kept.Add(i); total += size; } else dropped.Add(i);
        }
        return (kept, dropped);
    }

    // the user profile folder, the user name and the PC name become <USER> and <PC>
    // (documents: a Documents folder outside the profile, such as D:\Name\Documents or a work OneDrive, becomes <DOCS>)
    public static string Scrub(string text, string profile, string user, string pc, string? documents = null)
    {
        var s = pc.Length > 2 ? text.Replace(pc, "<PC>", StringComparison.OrdinalIgnoreCase) : text; // (first: the PC name may contain the user name)
        if (documents is { Length: > 3 } d && !d.StartsWith(profile + "\\", StringComparison.OrdinalIgnoreCase))
            foreach (var p in new[] { d, d.Replace('\\', '/'), d.Replace("\\", "\\\\") }) s = s.Replace(p, "<DOCS>", StringComparison.OrdinalIgnoreCase);
        foreach (var p in new[] { profile, profile.Replace('\\', '/'), profile.Replace("\\", "\\\\") })
            if (p.Length > 3) s = s.Replace(p, "<USER>", StringComparison.OrdinalIgnoreCase);
        // (the name alone only as a word of its own: a user called "sim" leaves "Sims" as it is)
        if (user.Length > 2) s = System.Text.RegularExpressions.Regex.Replace(s, @"(?<![\p{L}\p{N}])" + System.Text.RegularExpressions.Regex.Escape(user) + @"(?![\p{L}\p{N}])", "<USER>", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
        return s;
    }

    public static string Scrub(string text) => Scrub(text, Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), Environment.UserName, Environment.MachineName,
        Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments));

    // A report goes only with what happened in the player's words: some text that is not blank
    public static bool Described(string? what) => !string.IsNullOrWhiteSpace(what);

    static string Read(Item i)
    {
        using var fs = new FileStream(i.Path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (fs.Length > TextTail) fs.Seek(-TextTail, SeekOrigin.End);
        using var r = new StreamReader(fs, Encoding.UTF8);
        return r.ReadToEnd();
    }

    // writes report-<time>.zip into dir; returns its path
    public static string Zip(string dir, List<Item> kept, List<Item> dropped, string header) => Zip(dir, kept, dropped, header, []);

    // the newest crash file from the last 12 hours, if the game or Apex Radiance wrote one
    public static Item? RecentCrash(IEnumerable<Item> items, DateTime now) =>
        items.Where(i => (i.Name.Contains("xcpt", StringComparison.OrdinalIgnoreCase) || i.Name.Contains("Crash", StringComparison.OrdinalIgnoreCase)) && now - i.Written < TimeSpan.FromHours(12))
             .OrderByDescending(i => i.Written).FirstOrDefault();

    // whose code the game stopped in, from Apex's own crash file of the last 12 hours ("Exception C0000005 at 1A2B3C4D Module+0x123"):
    // "apex", "modernization", or null when it was neither or no such file exists
    public static string? Culprit(IEnumerable<Item> items, DateTime now)
    {
        var crash = items.Where(i => i.Name.EndsWith("ApexRadiance_Crash.txt", StringComparison.OrdinalIgnoreCase) && now - i.Written < TimeSpan.FromHours(12))
                         .OrderByDescending(i => i.Written).FirstOrDefault();
        if (crash is null) return null;
        try { return CulpritOf(File.ReadLines(crash.Path).Take(8)); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    public static string? CulpritOf(IEnumerable<string> lines)
    {
        foreach (var l in lines)
        {
            var m = System.Text.RegularExpressions.Regex.Match(l, @"^Exception [0-9A-F]+ at [0-9A-F]+ (.+?)\+0x[0-9A-F]+");
            if (!m.Success) continue;
            var module = m.Groups[1].Value.ToLowerInvariant();
            return module is "apexradiance.asi" or "s3ssapex.asi" ? "apex" : module.StartsWith("ts3native", StringComparison.Ordinal) ? "modernization" : null;
        }
        return null;
    }

    // after a report arrived: the captures it took and the crash and error files it sent go to the Recycle Bin. Settings
    // (toml, ini) and running logs stay: they are in use, and the next report needs them
    public static bool Disposable(Item i) => i.Name.Contains("xcpt", StringComparison.OrdinalIgnoreCase) || i.Name.Contains("_Crash.", StringComparison.OrdinalIgnoreCase)
        || i.Name.Contains("ScriptError_", StringComparison.OrdinalIgnoreCase) || i.Name.Contains("_Error_", StringComparison.OrdinalIgnoreCase);

    public static (int Captures, int Files, long Bytes) RecycleSent(IEnumerable<GameCapture> captures, IEnumerable<Item> sent, Action<string> recycle)
    {
        var (caps, files, bytes) = (0, 0, 0L);
        foreach (var c in captures)
            try { recycle(c.Dir); caps++; bytes += c.Size; }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or SetupException) { }
        foreach (var i in sent.Where(Disposable))
            try { recycle(i.Path); files++; bytes += i.Size; }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or SetupException) { }
        return (caps, files, bytes);
    }

    static readonly string[] TextKinds = [".txt", ".log", ".csv", ".toml", ".ini", ".xml", ".json", ".md"];

    // the captures the player ticked go in whole, under captures/<folder>; their text files are scrubbed like the logs
    public static string Zip(string dir, List<Item> kept, List<Item> dropped, string header, IReadOnlyList<GameCapture> captures)
    {
        Directory.CreateDirectory(dir);
        var path = Path.Combine(dir, FormattableString.Invariant($"report-{DateTime.Now:yyyyMMdd-HHmmss}.zip"));
        using var zip = ZipFile.Open(path, ZipArchiveMode.Create);
        var manifest = new StringBuilder(header).AppendLine();
        // the last play sessions Apex Launcher followed: their names match the logs and crash reports below
        if (SessionHistory.List().Take(3).ToList() is { Count: > 0 } sessions)
        {
            manifest.AppendLine("Last sessions (newest first):");
            foreach (var s in sessions)
                manifest.AppendLine($"  {s.Id ?? "(no name)"}: {s.Started:yyyy-MM-dd HH:mm}, played {s.Played:h\\:mm}, ended {s.End}, exit code 0x{s.ExitCode:X8}, memory peak {s.PeakBytes >> 20} MB");
            manifest.AppendLine();
        }
        manifest.AppendLine("Included:");
        foreach (var i in kept)
        {
            try
            {
                var text = Scrub(Read(i));
                // (the game names its error files after the PC: entry names are scrubbed like the text)
                using var w = new StreamWriter(zip.CreateEntry(Scrub(i.Name), CompressionLevel.Optimal).Open(), new UTF8Encoding(false));
                w.Write(text);
                manifest.AppendLine($"  {Scrub(i.Name)} ({i.Size / 1024} KB)" + (i.Size > TextTail ? ", last 6 MB only" : ""));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { manifest.AppendLine($"  {Scrub(i.Name)}: could not be read"); }
        }
        foreach (var c in captures)
        {
            var folder = Scrub(Path.GetFileName(c.Dir));
            manifest.AppendLine($"  captures/{folder} ({c.Size / 1024} KB)" + (c.Title.Length > 0 ? $": {c.Title}" : ""));
            List<string> files;
            try { files = Directory.EnumerateFiles(c.Dir, "*", SearchOption.AllDirectories).ToList(); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { manifest.AppendLine($"  captures/{folder}: could not be read"); continue; } // (deleted or moved since it was ticked)
            foreach (var f in files)
            {
                var entry = "captures/" + folder + "/" + Scrub(Path.GetRelativePath(c.Dir, f).Replace(Path.DirectorySeparatorChar, '/'));
                try
                {
                    if (TextKinds.Contains(Path.GetExtension(f).ToLowerInvariant()))
                    {
                        using var w = new StreamWriter(zip.CreateEntry(entry, CompressionLevel.Optimal).Open(), new UTF8Encoding(false));
                        w.Write(Scrub(Read(new Item(f, entry, new FileInfo(f).Length, default))));
                    }
                    else
                    {
                        using var from = new FileStream(f, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                        using var to = zip.CreateEntry(entry, Path.GetExtension(f).Equals(".png", StringComparison.OrdinalIgnoreCase) ? CompressionLevel.NoCompression : CompressionLevel.Optimal).Open();
                        from.CopyTo(to);
                    }
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { manifest.AppendLine($"  {entry}: could not be read"); }
            }
        }
        if (dropped.Count > 0) { manifest.AppendLine("Left out (over the 24 MB limit):"); foreach (var i in dropped) manifest.AppendLine($"  {i.Name} ({i.Size / 1024} KB)"); }
        manifest.AppendLine("User name and PC name are replaced by <USER> and <PC> in text files. Saves and mod files are never included (mods/mods-inventory.txt lists their names).");
        using (var w = new StreamWriter(zip.CreateEntry("manifest.txt").Open(), new UTF8Encoding(false))) w.Write(Scrub(manifest.ToString()));
        return path;
    }

    // the whole URL stays under UrlCap: a long body is cut
    public static string IssueUrl(string repo, string title, string body, string labels = "")
    {
        string U(string b) => $"https://github.com/{repo}/issues/new?title={Uri.EscapeDataString(title)}&body={Uri.EscapeDataString(b)}" + (labels.Length > 0 ? "&labels=" + Uri.EscapeDataString(labels) : "");
        var url = U(body);
        while (url.Length > UrlCap && body.Length > 0) { body = body[..Math.Max(0, body.Length - Math.Max(50, (url.Length - UrlCap) / 3))]; url = U(body); }
        return url;
    }
}

// When the relay cannot be used the zip stays on disk and the player reports through GitHub as before: the prefilled issue page + the zip in Explorer.
public static class SendLogsFallback
{
    public static string Run(string repo, string zip, string info, Action<string, string?> open)
    {
        var text = SendLogs.Scrub($"{info}\n\n## What happened?\n\n\n\nDrag the {Path.GetFileName(zip)} file from the Explorer window that just opened into this box.\n");
        var url = SendLogs.IssueUrl(repo, "Problem report", text, "bug");
        open("explorer.exe", $"/select,\"{zip}\"");
        open(url, null);
        return url;
    }
}
