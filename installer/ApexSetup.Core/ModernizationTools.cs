using System.Diagnostics;
using System.Globalization;
using System.Text.Json;

namespace ApexSetup;

// The tools run from Health: Apex Radiance's own (apex.tools.json beside the launcher, always) and Sims 3 Modernization's
// (Game\Bin\ts3native.tools.json, only with Game\Bin\ts3native.asi). The launcher only calls them and shows what they say: it
// knows no tool by name. One schema for both:
//   {"schema":1,"version":"..","tools":[{"id","title","description","minutes","kind":"ps1|exe","runner":"<path under the source's folder>",
//    "drivesGame":true,"args":[..],"options":[{"id","label","args":[..]}],"result":"bench-v1","needsGameClosed":true}]}
// A runner prints "progress: <0-100> <text>" and "result: <path>", writes a result JSON (schema 1) to the -ResultJson path and
// exits 0 (passed), 1 (failed) or 2 (cancelled). Cancelling kills the runner's process tree.
public static class ModernizationTools
{
    public sealed record Option(string Id, string Label, IReadOnlyList<string> Args);
    public sealed record Tool(string Id, string Title, string Description, int Minutes, string Runner, IReadOnlyList<string> Args,
        IReadOnlyList<Option> Options, string ResultKind, bool NeedsGameClosed, string Kind = "ps1", bool DrivesGame = true);
    public sealed record Metric(string Source, string Name, double Value, string Unit);
    // one section of Health: a heading and the tools of one source
    public sealed record Source(string Id, string Title, IReadOnlyList<Tool> Tools);
    public sealed record Arm(string Name, double FpsAvg, double FpsP1, double HitchP99Ms, double HitchMaxMs, int Over250, int Over1000);
    // Arms only for "bench-v1"; Metrics for every kind; every other kind shows Status, Reason and Log
    public sealed record Result(string Status, string Reason, string Version, DateTime Started, int Minutes, IReadOnlyList<Arm> Arms, string ReportZip, string Log, IReadOnlyList<Metric> Metrics);
    public enum Outcome { Pass, Fail, Cancelled }
    public sealed record Run(Outcome Outcome, Result? Result, string Reason, string ResultPath);

    public const string AsiName = "ts3native.asi", ManifestName = "ts3native.tools.json", ApexManifestName = "apex.tools.json", BenchKind = "bench-v1";

    // the sections to show: Apex Radiance's tools (beside the launcher), then Modernization's (Game\Bin); a section with no tool is left out
    public static List<Source> Sources(string? bin, string? launcherDir = null)
    {
        var list = new List<Source>();
        var apex = Detect(launcherDir ?? AppContext.BaseDirectory, ApexManifestName, null);
        if (apex.Count > 0) list.Add(new Source("apex", "Apex Radiance tools", apex));
        var mod = bin is null ? new() : Detect(bin);
        if (mod.Count > 0) list.Add(new Source("modernization", "Sims 3 Modernization tools", mod));
        return list;
    }

    // Modernization's valid tools; empty hides the section (no files, a bad schema, or no tool with a runner of its kind inside Bin)
    public static List<Tool> Detect(string bin) => Detect(bin, ManifestName, AsiName);

    // dir is the folder the runners must stay in; needs, when set, is a file that must be there too
    public static List<Tool> Detect(string dir, string manifest, string? needs)
    {
        var tools = new List<Tool>();
        try
        {
            var file = Path.Combine(dir, manifest);
            if ((needs is not null && !File.Exists(Path.Combine(dir, needs))) || !File.Exists(file)) return tools;
            using var doc = JsonDocument.Parse(File.ReadAllText(file));
            var r = doc.RootElement;
            if (r.ValueKind != JsonValueKind.Object || Int(r, "schema") != 1 || !r.TryGetProperty("tools", out var arr) || arr.ValueKind != JsonValueKind.Array) return tools;
            foreach (var t in arr.EnumerateArray().Where(t => t.ValueKind == JsonValueKind.Object))
            {
                var id = Str(t, "id");
                var kind = Str(t, "kind") is { Length: > 0 } k ? k : "ps1";
                if (id.Length == 0 || RunnerPath(dir, Str(t, "runner"), kind) is not { } runner || tools.Any(x => x.Id == id)) continue;
                var opts = new List<Option>();
                if (t.TryGetProperty("options", out var o) && o.ValueKind == JsonValueKind.Array)
                    foreach (var x in o.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.Object && Str(x, "id").Length > 0))
                        opts.Add(new Option(Str(x, "id"), Str(x, "label") is { Length: > 0 } l ? l : Str(x, "id"), Args(x)));
                var title = Str(t, "title");
                tools.Add(new Tool(id, title.Length > 0 ? title : id, Str(t, "description"), Math.Max(0, Int(t, "minutes")), runner, Args(t), opts, Str(t, "result"), Bool(t, "needsGameClosed"), kind, !t.TryGetProperty("drivesGame", out var dg) || dg.ValueKind != JsonValueKind.False));
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return new(); }
        return tools;
    }

    // the runner's full path, or null: it must be relative, free of "..", a .ps1 (kind ps1) or .exe (kind exe) and an existing file inside bin
    public static string? RunnerPath(string bin, string runner, string kind = "ps1")
    {
        var ext = kind switch { "ps1" => ".ps1", "exe" => ".exe", _ => null };
        if (ext is null || runner.Length == 0 || Path.IsPathRooted(runner) || runner.Contains(':') || !runner.EndsWith(ext, StringComparison.OrdinalIgnoreCase)
            || runner.Split('/', '\\').Contains("..")) return null;
        var full = Path.GetFullPath(Path.Combine(bin, runner));
        var root = Path.GetFullPath(bin).TrimEnd('\\', '/') + Path.DirectorySeparatorChar;
        return full.StartsWith(root, StringComparison.OrdinalIgnoreCase) && File.Exists(full) ? full : null;
    }

    // "progress: 40 Loading the world" -> (40, "Loading the world"); anything else is not progress
    public static (int Percent, string Text)? ParseProgress(string? line)
    {
        if (line is null || !line.StartsWith("progress:", StringComparison.Ordinal)) return null;
        var rest = line["progress:".Length..].Trim();
        var cut = rest.IndexOf(' ');
        if (!int.TryParse(cut < 0 ? rest : rest[..cut], NumberStyles.None, CultureInfo.InvariantCulture, out var p)) return null;
        return (Math.Min(p, 100), cut < 0 ? "" : rest[(cut + 1)..].Trim());
    }

    public static string? ParseResultLine(string? line) =>
        line is not null && line.StartsWith("result:", StringComparison.Ordinal) && line["result:".Length..].Trim() is { Length: > 0 } p ? p : null;

    public static Result? ParseResult(string json, string kind = "")
    {
        try
        {
            using var doc = JsonDocument.Parse(json);
            var r = doc.RootElement;
            var status = Str(r, "status");
            if (r.ValueKind != JsonValueKind.Object || Int(r, "schema") != 1 || status is not ("pass" or "fail" or "cancelled")) return null;
            var arms = new List<Arm>();
            if (kind == BenchKind && r.TryGetProperty("arms", out var a) && a.ValueKind == JsonValueKind.Array)
                foreach (var x in a.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.Object))
                    arms.Add(new Arm(Str(x, "name"), Num(x, "fps_avg"), Num(x, "fps_p1"), Num(x, "hitch_p99_ms"), Num(x, "hitch_max_ms"), (int)Num(x, "over_250"), (int)Num(x, "over_1000")));
            var metrics = new List<Metric>();
            if (r.TryGetProperty("metrics", out var ms) && ms.ValueKind == JsonValueKind.Array)
                foreach (var x in ms.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.Object && Str(x, "name").Length > 0 && x.TryGetProperty("value", out var v) && v.ValueKind == JsonValueKind.Number))
                    metrics.Add(new Metric(Str(x, "source"), Str(x, "name"), Num(x, "value"), Str(x, "unit")));
            DateTime.TryParse(Str(r, "started"), CultureInfo.InvariantCulture, DateTimeStyles.AdjustToUniversal | DateTimeStyles.AssumeUniversal, out var started);
            return new Result(status, Str(r, "reason"), Str(r, "version"), started, Int(r, "minutes"), arms, Str(r, "report_zip"), Str(r, "log"), metrics);
        }
        catch (JsonException) { return null; }
    }

    // Only one tool that drives the game runs at a time, across both sources and with the game's own Play: a tool whose runner
    // started the game takes Game\Bin\ts3tools.lock ({"pid","tool","started"}) for its run. Tools with drivesGame false run alongside.
    public enum LockState { None, Busy, Stale }
    public static string LockPath(string bin) => Path.Combine(bin, "ts3tools.lock");

    // Busy: the file names a process that is alive; Stale: it names one that is gone (its runner tidies up at its next run)
    public static (LockState State, string Tool) ReadLock(string bin, Func<int, bool>? alive = null)
    {
        try
        {
            if (!File.Exists(LockPath(bin))) return (LockState.None, "");
            using var doc = JsonDocument.Parse(File.ReadAllText(LockPath(bin)));
            var r = doc.RootElement;
            var pid = Int(r, "pid");
            return ((alive ?? ProcessAlive)(pid) ? LockState.Busy : LockState.Stale, Str(r, "tool"));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return (LockState.Stale, ""); }
    }

    static bool ProcessAlive(int pid)
    {
        if (pid <= 0) return false;
        try { using var p = Process.GetProcessById(pid); return !p.HasExited; }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception) { return false; }
    }

    // why Run is off, in the launcher's words (null: it can run). otherDriving: a tool that drives the game runs from here now.
    public static string? WhyNot(Tool tool, bool otherDriving, bool gameRunning, LockState lockState)
    {
        if (tool.DrivesGame && (otherDriving || lockState == LockState.Busy)) return "Another tool is running";
        if ((tool.DrivesGame || tool.NeedsGameClosed) && gameRunning) return "Close The Sims 3 first";
        return null;
    }

    public static Outcome OutcomeOf(int exitCode) => exitCode switch { 0 => Outcome.Pass, 2 => Outcome.Cancelled, _ => Outcome.Fail };

    // the arguments after powershell.exe: a list, never a shell string
    public static List<string> Arguments(Tool tool, Option? option, string resultPath)
    {
        var a = tool.Kind == "exe" ? new List<string>() : new List<string> { "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", tool.Runner };
        a.AddRange(tool.Args);
        if (option is not null) a.AddRange(option.Args);
        a.Add("-ResultJson");
        a.Add(resultPath);
        return a;
    }

    public static (Arm On, Arm Off)? Pair(Result r) =>
        r.Arms.FirstOrDefault(a => a.Name == "on") is { } on && r.Arms.FirstOrDefault(a => a.Name == "off") is { } off ? (on, off) : null;

    // Runs the tool and returns when it ends. onProgress gets each progress line (any thread). Cancelling kills the process
    // tree and returns Cancelled. A run that ends without a readable result is a failure with the reason said.
    public static async Task<Run> RunAsync(Tool tool, Option? option, string resultPath, Action<int, string> onProgress, CancellationToken cancel)
    {
        var psi = new ProcessStartInfo(tool.Kind == "exe" ? tool.Runner : "powershell.exe") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
        foreach (var a in Arguments(tool, option, resultPath)) psi.ArgumentList.Add(a);
        using var p = new Process { StartInfo = psi };
        string? reported = null;
        p.OutputDataReceived += (_, e) =>
        {
            if (ParseProgress(e.Data) is { } pr) onProgress(pr.Percent, pr.Text);
            else if (ParseResultLine(e.Data) is { } path) reported = path;
        };
        p.ErrorDataReceived += (_, _) => { }; // (drained so a full pipe never stalls the runner)
        try { p.Start(); }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException) { return new Run(Outcome.Fail, null, e.Message, resultPath); }
        p.BeginOutputReadLine();
        p.BeginErrorReadLine();
        try { await p.WaitForExitAsync(cancel); }
        catch (OperationCanceledException)
        {
            try { p.Kill(entireProcessTree: true); } catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { }
            try { await p.WaitForExitAsync(); } catch (Exception) { }
            return new Run(Outcome.Cancelled, null, "", resultPath);
        }
        p.WaitForExit(); // (flushes the output events)
        var outcome = OutcomeOf(p.ExitCode);
        var file = reported ?? resultPath;
        Result? res = null;
        try { res = File.Exists(file) ? ParseResult(File.ReadAllText(file), tool.ResultKind) : null; } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        if (outcome == Outcome.Pass && (res is null || res.Status != "pass")) outcome = Outcome.Fail;
        var reason = res?.Reason is { Length: > 0 } why ? why : outcome == Outcome.Fail ? (res is null ? "The tool ended without a result." : "The tool failed.") : "";
        return new Run(outcome, res, reason, file);
    }

    static List<string> Args(JsonElement e) =>
        e.TryGetProperty("args", out var v) && v.ValueKind == JsonValueKind.Array ? v.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.String).Select(x => x.GetString()!).ToList() : new();
    static string Str(JsonElement e, string name) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
    static double Num(JsonElement e, string name) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.Number && v.TryGetDouble(out var d) ? d : 0;
    static int Int(JsonElement e, string name) => (int)Num(e, name);
    static bool Bool(JsonElement e, string name) => e.ValueKind == JsonValueKind.Object && e.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.True;
}
