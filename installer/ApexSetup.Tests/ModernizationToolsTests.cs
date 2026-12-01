// Offline checks of the Modernization tools: manifest gating, runner rules, progress and result parsing, exit codes and cancel,
// with a fake runner script (a real powershell.exe run on a fake Game\Bin in %TEMP%).
using ApexSetup;
using static ApexSetup.ModernizationTools;

static class ModernizationToolsTests
{
    const string Fake = """
        param([string]$Mode, [switch]$Launcher, [string]$ResultJson, [string]$Arms)
        Write-Output "progress: 10 Starting"
        Write-Output "progress: 55"
        Write-Output "noise"
        if ($Mode -eq 'hang') { Start-Sleep -Seconds 120 }
        if ($Mode -eq 'nores') { exit 0 }
        $st = @{ pass = 'pass'; fail = 'fail'; cancel = 'cancelled' }[$Mode]
        $why = if ($Mode -eq 'fail') { 'Game did not start' } else { '' }
        $on = '{"name":"on","fps_avg":60.5,"fps_p1":40,"hitch_p99_ms":30,"hitch_max_ms":200,"over_250":1,"over_1000":0}'
        $off = '{"name":"off","fps_avg":55,"fps_p1":35,"hitch_p99_ms":40,"hitch_max_ms":300,"over_250":3,"over_1000":1}'
        $arms = if ($Arms -eq 'ab') { "$on,$off" } else { $on }
        $m = '{"source":"apex","name":"GPU time","value":4.5,"unit":"ms"},{"source":"modernization","name":"Cache hits","value":120,"unit":"count"}'
        $json = '{"schema":1,"status":"' + $st + '","reason":"' + $why + '","version":"1.0","started":"2026-12-01T10:00:00Z","minutes":5,"arms":[' + $arms + '],"metrics":[' + $m + '],"report_zip":"","log":"C:/x/log.txt"}'
        Set-Content -Path $ResultJson -Value $json
        Write-Output "result: $ResultJson"
        exit @{ pass = 0; fail = 1; cancel = 2 }[$Mode]
        """;

    public static void Run(Action<bool, string> check)
    {
        var root = Directory.CreateTempSubdirectory("ApexToolsTest-").FullName;
        try
        {
            var bin = Path.Combine(root, "Bin");
            Directory.CreateDirectory(Path.Combine(bin, "tools"));
            File.WriteAllText(Path.Combine(bin, "tools", "run.ps1"), Fake);
            string Man(string tool) => "{\"schema\":1,\"version\":\"1\",\"tools\":[" + tool + "]}";
            string T(string runner, string extra = "") => "{\"id\":\"benchmark\",\"title\":\"Benchmark\",\"description\":\"d\",\"minutes\":5,\"runner\":" + System.Text.Json.JsonSerializer.Serialize(runner)
                + ",\"args\":[\"-Launcher\",\"-Mode\",\"pass\"],\"options\":[{\"id\":\"quick\",\"label\":\"Quick\",\"args\":[\"-Arms\",\"on\"]},{\"id\":\"compare\",\"label\":\"Compare\",\"args\":[\"-Arms\",\"ab\"]}],\"result\":\"bench-v1\",\"needsGameClosed\":true" + extra + "}";
            void Write(string name, string text) => File.WriteAllText(Path.Combine(bin, name), text);

            // gating
            check(Detect(bin).Count == 0, "tools: nothing installed, no card");
            Write(ManifestName, Man(T("tools/run.ps1")));
            check(Detect(bin).Count == 0, "tools: manifest without ts3native.asi, no card");
            File.Delete(Path.Combine(bin, ManifestName));
            Write(AsiName, "x");
            check(Detect(bin).Count == 0, "tools: asi without manifest, no card");
            Write(ManifestName, Man(T("tools/run.ps1")));
            var tools = Detect(bin);
            check(tools.Count == 1 && tools[0].Title == "Benchmark" && tools[0].Minutes == 5 && tools[0].Options.Count == 2 && tools[0].NeedsGameClosed && tools[0].ResultKind == BenchKind
                  && tools[0].Options[1].Args.SequenceEqual(new[] { "-Arms", "ab" }), "tools: asi and manifest give the tool with its options");
            Write(ManifestName, "{\"schema\":2,\"tools\":[" + T("tools/run.ps1") + "]}");
            check(Detect(bin).Count == 0, "tools: an unknown schema hides the card");
            Write(ManifestName, "not json");
            check(Detect(bin).Count == 0, "tools: a broken manifest hides the card");
            foreach (var bad in new[] { "../run.ps1", "tools/../../x.ps1", @"C:\Windows\x.ps1", "/tools/run.ps1", "tools/run.exe", "tools/missing.ps1", "" })
            {
                Write(ManifestName, Man(T(bad)));
                check(Detect(bin).Count == 0, $"tools: runner \"{bad}\" is refused");
            }
            Write(ManifestName, Man(T("tools/run.ps1") + "," + T("tools/run.ps1")));
            check(Detect(bin).Count == 1, "tools: a repeated id counts once");
            Write(ManifestName, Man(T("tools/run.ps1").Replace("\"id\":\"benchmark\"", "\"id\":\"other\"").Replace("\"result\":\"bench-v1\"", "\"result\":\"new-kind\"")));
            check(Detect(bin) is [{ Id: "other", ResultKind: "new-kind" }], "tools: any tool id and result kind passes");

            // two sources and the kinds
            var apexDir = Path.Combine(root, "Launcher");
            Directory.CreateDirectory(Path.Combine(apexDir, "t"));
            File.WriteAllText(Path.Combine(apexDir, "t", "m.exe"), "x");
            File.WriteAllText(Path.Combine(apexDir, "t", "m.ps1"), "x");
            File.WriteAllText(Path.Combine(bin, "tools", "m.exe"), "x");
            string Ap(string text) => text;
            Write(ManifestName, Man(T("tools/run.ps1")));
            check(Sources(null, apexDir).Count == 0, "sources: no apex.tools.json and a missing launcher folder give no section");
            File.WriteAllText(Path.Combine(apexDir, ApexManifestName), "{\"schema\":1,\"tools\":[]}");
            check(Sources(null, apexDir).Count == 0 && Sources(bin, apexDir).Select(x => x.Id).SequenceEqual(new[] { "modernization" }), "sources: an empty Apex list is hidden, Modernization's shows");
            File.WriteAllText(Path.Combine(apexDir, ApexManifestName), Man(T("t/m.exe").Replace("\"id\":\"benchmark\"", "\"id\":\"gpu\",\"kind\":\"exe\"")));
            var both = Sources(bin, apexDir);
            check(both.Select(x => x.Id).SequenceEqual(new[] { "apex", "modernization" }) && both[0].Tools[0].Kind == "exe" && both[0].Title == "Apex Radiance tools" && both[1].Title == "Sims 3 Modernization tools", "sources: Apex's section first, then Modernization's");
            File.Delete(Path.Combine(bin, AsiName));
            check(Sources(bin, apexDir).Select(x => x.Id).SequenceEqual(new[] { "apex" }), "sources: Apex's tools show without Modernization; Modernization's need its asi");
            Write(AsiName, "x");
            File.WriteAllText(Path.Combine(apexDir, ApexManifestName), Man(T("../Bin/tools/run.ps1")));
            check(Sources(null, apexDir).Count == 0, "sources: an Apex runner cannot leave the launcher folder, and cannot reach Bin");
            File.WriteAllText(Path.Combine(apexDir, ApexManifestName), Man(T("tools/run.ps1")));
            check(Sources(null, apexDir).Count == 0, "sources: an Apex runner that is only in Bin is not found");
            check(RunnerPath(apexDir, "t/m.exe", "exe") is not null && RunnerPath(apexDir, "t/m.exe", "ps1") is null && RunnerPath(apexDir, "t/m.ps1", "exe") is null
                  && RunnerPath(apexDir, "t/m.ps1", "cmd") is null && RunnerPath(apexDir, @"t\..\t\m.exe", "exe") is null && RunnerPath(apexDir, Path.Combine(apexDir, "t", "m.exe"), "exe") is null,
                  "kinds: ps1 runs .ps1, exe runs .exe, anything else is refused, no .., no absolute path");
            var exe = new Tool("e", "E", "", 1, "C:\\x\\m.exe", new[] { "--fast" }, new Option[0], "", false, "exe");
            check(Arguments(exe, new Option("o", "O", new[] { "-n", "2" }), "r.json").SequenceEqual(new[] { "--fast", "-n", "2", "-ResultJson", "r.json" }), "kinds: an exe gets its arguments as a list, with no powershell flags");

            // one tool that drives the game at a time, and the shared lock
            var lockBin = Path.Combine(root, "LockBin");
            Directory.CreateDirectory(lockBin);
            check(ReadLock(lockBin).State == LockState.None, "lock: no file, no lock");
            File.WriteAllText(LockPath(lockBin), "{\"pid\":4242,\"tool\":\"benchmark\",\"started\":\"2026-12-01T10:00:00Z\"}");
            check(ReadLock(lockBin, pid => pid == 4242) is (LockState.Busy, "benchmark"), "lock: a live pid is busy, with the tool's name");
            check(ReadLock(lockBin, _ => false) is (LockState.Stale, "benchmark"), "lock: a dead pid is stale");
            File.WriteAllText(LockPath(lockBin), "garbage");
            check(ReadLock(lockBin).State == LockState.Stale, "lock: an unreadable file is stale, not busy");
            File.WriteAllText(LockPath(lockBin), "{\"pid\":" + Environment.ProcessId + ",\"tool\":\"t\"}");
            check(ReadLock(lockBin).State == LockState.Busy, "lock: the real process check sees a live pid");
            File.WriteAllText(LockPath(lockBin), "{\"pid\":2147483000,\"tool\":\"t\"}");
            check(ReadLock(lockBin).State == LockState.Stale, "lock: the real process check sees a missing pid");
            var baseTool = Detect(bin)[0];
            var drives = baseTool with { DrivesGame = true };
            var light = baseTool with { DrivesGame = false, NeedsGameClosed = false };
            check(WhyNot(drives, false, false, LockState.None) is null && WhyNot(drives, true, false, LockState.None) == "Another tool is running"
                  && WhyNot(drives, false, false, LockState.Busy) == "Another tool is running" && WhyNot(drives, false, false, LockState.Stale) is null,
                  "lock: a driving tool waits for another driving tool and a live lock, not for a stale one");
            check(WhyNot(drives, false, true, LockState.None) == "Close The Sims 3 first" && WhyNot(light, true, true, LockState.Busy) is null, "lock: Play's game blocks a driving tool; a tool that does not drive runs alongside");
            Write(ManifestName, Man(T("tools/run.ps1", ",\"drivesGame\":false")));
            var lightTool = Detect(bin)[0];
            Write(ManifestName, Man(T("tools/run.ps1")));
            check(!lightTool.DrivesGame && Detect(bin)[0].DrivesGame, "lock: drivesGame is true unless the manifest says false");

            // progress and result lines
            check(ParseProgress("progress: 40 Loading the world") is (40, "Loading the world") && ParseProgress("progress: 7") is (7, "") && ParseProgress("progress: 250 x") is (100, "x"),
                  "progress: percent and text, capped at 100");
            check(ParseProgress("progress: x") is null && ParseProgress("hello") is null && ParseProgress(null) is null && ParseProgress("progress: -3 a") is null, "progress: other lines are ignored");
            check(ParseResultLine("result: C:\\a b\\r.json") == "C:\\a b\\r.json" && ParseResultLine("result:") is null && ParseResultLine("progress: 1") is null, "result line: the path");

            // result JSON
            var ok = "{\"schema\":1,\"status\":\"pass\",\"reason\":\"\",\"version\":\"1.2\",\"started\":\"2026-12-01T10:00:00Z\",\"minutes\":8,\"arms\":[{\"name\":\"on\",\"fps_avg\":60.5,\"fps_p1\":40,\"hitch_p99_ms\":30,\"hitch_max_ms\":200,\"over_250\":1,\"over_1000\":0},{\"name\":\"off\",\"fps_avg\":55,\"fps_p1\":35,\"hitch_p99_ms\":40,\"hitch_max_ms\":300,\"over_250\":3,\"over_1000\":1}],\"report_zip\":\"\",\"log\":\"L\",\"metrics\":[{\"source\":\"apex\",\"name\":\"GPU time\",\"value\":4.5,\"unit\":\"ms\"},{\"name\":\"bad\"},{\"source\":\"x\",\"name\":\"Cache\",\"value\":3,\"unit\":\"count\"}]}";
            var r = ParseResult(ok, BenchKind);
            check(r is { Status: "pass", Minutes: 8, Log: "L" } && r.Arms.Count == 2 && r.Arms[0].FpsAvg == 60.5 && r.Arms[1].Over1000 == 1 && r.Started.Year == 2026 && Pair(r) is { } pr && pr.On.FpsAvg > pr.Off.FpsAvg,
                  "result: a bench-v1 result with both arms");
            check(r!.Metrics.Count == 2 && r.Metrics[0] == new Metric("apex", "GPU time", 4.5, "ms") && r.Metrics[1].Unit == "count" && ParseResult(ok, "other")!.Metrics.Count == 2, "result: metrics (an entry without a value is dropped) come with every kind");
            check(ParseResult(ok, "other")!.Arms.Count == 0 && ParseResult(ok, "other")!.Status == "pass", "result: an unknown kind keeps only status, reason and log");
            check(ParseResult("{\"schema\":2,\"status\":\"pass\"}") is null && ParseResult("{\"schema\":1,\"status\":\"maybe\"}") is null && ParseResult("[1]") is null && ParseResult("{") is null, "result: bad schema, status or JSON is refused");
            check(OutcomeOf(0) == Outcome.Pass && OutcomeOf(1) == Outcome.Fail && OutcomeOf(2) == Outcome.Cancelled && OutcomeOf(-1) == Outcome.Fail && OutcomeOf(5) == Outcome.Fail, "exit codes: 0 pass, 1 fail, 2 cancelled, others fail");

            // the command line is an argument list in this order, result path last
            Write(ManifestName, Man(T("tools/run.ps1")));
            var tool = Detect(bin)[0];
            var args = Arguments(tool, tool.Options[1], @"C:\r s\x.json");
            check(args.SequenceEqual(new[] { "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", tool.Runner, "-Launcher", "-Mode", "pass", "-Arms", "ab", "-ResultJson", @"C:\r s\x.json" }), "run: the arguments are a list, the result path last");

            // real runs of the fake runner
            Tool With(string mode) => tool with { Args = new[] { "-Launcher", "-Mode", mode } };
            var res = Path.Combine(root, "result.json");
            var seen = new List<(int, string)>();
            var run = ModernizationTools.RunAsync(With("pass"), tool.Options[1], res, (p, t) => { lock (seen) seen.Add((p, t)); }, CancellationToken.None).GetAwaiter().GetResult();
            check(run.Outcome == Outcome.Pass && run.Result is { Arms.Count: 2, Metrics.Count: 2 } && seen.Contains((10, "Starting")) && seen.Contains((55, "")), "run: pass with progress and both arms");
            run = ModernizationTools.RunAsync(With("pass"), tool.Options[0], res, (_, _) => { }, CancellationToken.None).GetAwaiter().GetResult();
            check(run.Outcome == Outcome.Pass && run.Result is { Arms.Count: 1 }, "run: the quick option passes -Arms on");
            run = ModernizationTools.RunAsync(With("fail"), null, res, (_, _) => { }, CancellationToken.None).GetAwaiter().GetResult();
            check(run.Outcome == Outcome.Fail && run.Reason == "Game did not start" && run.Result?.Log == "C:/x/log.txt", "run: exit 1 fails with the reason and the log");
            run = ModernizationTools.RunAsync(With("cancel"), null, res, (_, _) => { }, CancellationToken.None).GetAwaiter().GetResult();
            check(run.Outcome == Outcome.Cancelled, "run: exit 2 is cancelled");
            run = ModernizationTools.RunAsync(With("nores"), null, Path.Combine(root, "none.json"), (_, _) => { }, CancellationToken.None).GetAwaiter().GetResult();
            check(run.Outcome == Outcome.Fail && run.Result is null && run.Reason.Length > 0, "run: exit 0 without a result is a failure");
            using var cts = new CancellationTokenSource();
            var started = DateTime.UtcNow;
            var task = ModernizationTools.RunAsync(With("hang"), null, res, (p, _) => { if (p == 55) cts.Cancel(); }, cts.Token);
            check(task.Wait(60000) && task.Result.Outcome == Outcome.Cancelled && (DateTime.UtcNow - started).TotalSeconds < 60, "run: cancel kills the runner and returns cancelled");
        }
        catch (Exception e) { check(false, "tools: exception " + e); }
        finally { try { Directory.Delete(root, true); } catch (Exception) { } }
    }
}
