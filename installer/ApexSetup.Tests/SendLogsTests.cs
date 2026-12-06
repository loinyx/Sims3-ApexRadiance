using System.Net;
using System.Text;
using ApexSetup;

// "Send logs": the scrub, the size cap, the URL cap, the relay client, the DPAPI token and the GitHub fallback.
static class SendLogsTests
{
    public static void Run(Action<bool, string> check)
    {
        var s = SendLogs.Scrub(@"C:\Users\jane\Documents\a.log jane on JANE-PC /c:/users/jane/x", @"C:\Users\jane", "jane", "JANE-PC");
        check(!s.Contains("jane", StringComparison.OrdinalIgnoreCase) && s.Contains("<USER>") && s.Contains("<PC>"), "send logs: user name, profile path and PC name are scrubbed: " + s);
        var w = SendLogs.Scrub(@"The Sims 3 by sim at D:\Sim\Docs\x.log", @"C:\Users\sim", "sim", "PC1", @"D:\Sim\Docs");
        check(w == @"The Sims 3 by <USER> at <DOCS>\x.log", "send logs: a short user name only as a word; a Documents folder outside the profile is scrubbed: " + w);
        check(!SendLogs.Described(null) && !SendLogs.Described("") && !SendLogs.Described(" \r\n\t ") && SendLogs.Described("the kitchen goes dark"),
            "send logs: a report needs a description that is not blank");
        var items = Enumerable.Range(0, 5).Select(i => new SendLogs.Item("p" + i, "f" + i, 10L * 1024 * 1024, DateTime.Now.AddMinutes(-i))).ToList();
        var (kept, dropped) = SendLogs.Fit(items, 6L * 1024 * 1024);
        check(kept.Count == 4 && dropped.Count == 1 && dropped[0].Name == "f4", "send logs: the oldest file is dropped past the cap (each log counts its last 6 MB, deflated: 1.5 MB)");
        check(SendLogs.Packed("a/Screenshot.png", 9_000_000) == 9_000_000 && SendLogs.Packed("a/Light capture.txt", 40_000_000) == SendLogs.TextTail / 4,
            "send logs: a picture counts whole, a text file its last 6 MB deflated");
        var url = SendLogs.IssueUrl("o/r", "title", new string('x', 20000) + "é &?", "bug");
        check(url.Length <= SendLogs.UrlCap && url.StartsWith("https://github.com/o/r/issues/new?title=title&body=") && url.EndsWith("&labels=bug"), $"send logs: URL capped ({url.Length})");
        Relay(check);
        CaptchaTests(check);
        ContractTests(check);
        ReportsTests(check);
        SessionTests(check);
        WindowsEventsTests(check);
        ModsInventoryTests(check);
        BridgeLogsTests(check);
    }

    // the bridge's DXVK log goes to Apex Radiance\Bridge logs only where Game\Bin cannot be written, and Send logs takes it from there
    static void BridgeLogsTests(Action<bool, string> check)
    {
        var dir = Path.Combine(Path.GetTempPath(), "BridgeLogsTest-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            var (docs, bin) = (Path.Combine(dir, "Docs"), Path.Combine(dir, "Game", "Bin"));
            Directory.CreateDirectory(bin);
            var g = new Game(Path.Combine(dir, "Game"), bin, Path.Combine(bin, "TS3W.exe"), Edition.Other, "1.67");
            var logs = Launch.BridgeLogDir(docs);
            string? Env(bool writable)
            {
                var psi = new System.Diagnostics.ProcessStartInfo("x");
                psi.Environment.Remove("DXVK_LOG_PATH");
                Launch.SendBridgeLogs(psi, g, logs, _ => writable);
                return psi.Environment.TryGetValue("DXVK_LOG_PATH", out var v) ? v : null;
            }
            check(Env(false) is null && !Directory.Exists(logs), "bridge logs: no bridge, no DXVK_LOG_PATH");
            Directory.CreateDirectory(Path.Combine(bin, ".trex"));
            File.WriteAllText(Path.Combine(bin, ".trex", "NvRemixBridge.exe"), "");
            check(Env(true) is null, "bridge logs: a Game Bin folder that can be written keeps the bridge's log there");
            check(Env(false) == logs && Directory.Exists(logs), "bridge logs: a Game Bin folder that cannot be written sends it to " + logs);
            File.WriteAllText(Path.Combine(logs, "NvRemixBridge_d3d9.log"), "err: DXVK: VK_ERROR_DEVICE_LOST");
            var items = SendLogs.Collect(bin, docs, Path.Combine(dir, "launcher.log"));
            check(items.Any(i => i.Name == "remix/NvRemixBridge_d3d9.log"), "bridge logs: Send logs takes the bridge's log from Bridge logs: " + string.Join(", ", items.Select(i => i.Name)));
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }

    // the mods list in a report: the same script mod twice, identical copies, one name in two folders, packages too deep
    static void ModsInventoryTests(Action<bool, string> check)
    {
        var dir = Path.Combine(Path.GetTempPath(), "ModsInventoryTest-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            var docs = Path.Combine(dir, "Docs");
            var pk = Path.Combine(docs, "Mods", "Packages");
            void Put(string rel, string text) { var f = Path.Combine(pk, rel); Directory.CreateDirectory(Path.GetDirectoryName(f)!); File.WriteAllText(f, text); }
            Put(Path.Combine("A", "ld_MonoPatcher.package"), "same bytes");
            Put(Path.Combine("B", "C", "ld_MonoPatcher.package"), "same bytes");
            Put("Other.package", "different");
            Put(Path.Combine("1", "2", "3", "4", "5", "Deep.package"), "deep");
            var list = SendLogsMods.List(docs);
            check(list.Count == 4 && list.All(p => p.Assembly is null), "mods inventory: every package under Mods, no script in plain bytes: " + list.Count);
            var text = SendLogsMods.Text(list);
            var twice = text.IndexOf("SAME FILE TWICE", StringComparison.Ordinal);
            var a = Path.Combine("Packages", "A", "ld_MonoPatcher.package");
            var b = Path.Combine("Packages", "B", "C", "ld_MonoPatcher.package");
            check(twice >= 0 && text.IndexOf(a, twice, StringComparison.Ordinal) > twice && text.IndexOf(b, twice, StringComparison.Ordinal) > twice,
                "mods inventory: byte-identical copies are listed together: " + text);
            check(text.Contains("SAME FILE NAME IN TWO FOLDERS") && text.Contains("NOT LOADED") && text.Contains(Path.Combine("Packages", "1", "2", "3", "4", "5", "Deep.package")),
                "mods inventory: one name in two folders, and a package 6 folders deep, are named: " + text);
            SendLogsMods.Package P(string rel, string asm) => new(Path.Combine(docs, "Mods", rel), rel, 10, asm);
            var scripts = new List<SendLogsMods.Package>
            {
                P(Path.Combine("Packages", "x", "a.package"), "MonoPatcher"),
                P(Path.Combine("Packages", "y", "b.package"), "MonoPatcher"),
                P(Path.Combine("Packages", "z", "c.package"), "Sims3GameplaySystems"),
                P(Path.Combine("Packages", "z", "d.package"), "Sims3GameplaySystems"),
            };
            var st = SendLogsMods.Text(scripts);
            check(st.Contains("SAME SCRIPT MOD TWICE") && st.Contains("  MonoPatcher" + Environment.NewLine) && !st.Contains("  Sims3GameplaySystems" + Environment.NewLine),
                "mods inventory: one script assembly in two packages is flagged (the game's own assemblies, which core mods replace, are not): " + st);
            check(SendLogsMods.Text([scripts[0]]).Contains("No duplicate packages found."),
                "mods inventory: nothing to report says so");
            var path = SendLogsMods.Write(Path.Combine(dir, "Data"), docs);
            Directory.CreateDirectory(Path.Combine(dir, "logs"));
            File.WriteAllText(Path.Combine(dir, "logs", "merge-20261204-120000-000.log"), "moved");
            File.WriteAllText(Path.Combine(docs, "Mods", "Resource.cfg"), "Priority 500");
            File.WriteAllText(Path.Combine(dir, "conflicts.json"), "{}");
            SendLogsMods.Write(dir, docs, SendLogsMods.AtPlay);
            var items = SendLogs.Collect(Path.Combine(dir, "Bin"), docs, Path.Combine(dir, "launcher.log"), null, path);
            check(items.Any(i => i.Name == "mods/mods-inventory.txt"), "mods inventory: the list goes into the report under mods/");
            check(items.Any(i => i.Name == "launcher/logs/merge-20261204-120000-000.log") && items.Any(i => i.Name == "mods/Resource.cfg"),
                "send logs: the launcher's merge logs and Resource.cfg go into the report: " + string.Join(", ", items.Select(i => i.Name)));
            check(items.Any(i => i.Name == "launcher/conflicts.json") && items.Any(i => i.Name == "mods/" + SendLogsMods.AtPlay),
                "send logs: the last mods scan and the mods the last game started with go into the report: " + string.Join(", ", items.Select(i => i.Name)));
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }

    // Windows' record of the game's crashes goes into the report as a text file, newest first, with module and offset
    static void WindowsEventsTests(Action<bool, string> check)
    {
        var dir = Path.Combine(Path.GetTempPath(), "SendLogsTest-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            var t = new DateTime(2026, 12, 2, 23, 59, 26);
            var path = SendLogs.WriteWindowsEvents(dir, [new(t.AddHours(-8), "crash", "c0000005", "unknown", "0xa5357401"), new(t, "crash", "c0000095", "unknown", "0x95ce3992"),
                new(t.AddMinutes(-20), "gpu", "nvlddmkm 153")]);
            var lines = path is null ? [] : File.ReadAllLines(path);
            check(lines.Length == 4 && lines[1] == "2026-12-02 23:59:26  crash  c0000095  module unknown  offset 0x95ce3992" && lines[2].Contains("gpu    nvlddmkm 153")
                  && lines[3].EndsWith("offset 0xa5357401"), "send logs: Windows' crash records, newest first, with module and offset: " + string.Join(" | ", lines));
            check(SendLogs.WriteWindowsEvents(dir, []) is null, "send logs: no crash recorded, no file");
            var items = SendLogs.Collect(Path.Combine(dir, "Bin"), Path.Combine(dir, "Docs"), Path.Combine(dir, "launcher.log"), path);
            check(items.Any(i => i.Name == "windows/windows-events.txt"), "send logs: the record goes into the report under windows/");
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }

    // the session's name: passed to the game, and the logs and crash reports found by it
    static void SessionTests(Action<bool, string> check)
    {
        var id = Launch.NewSessionId();
        check(System.Text.RegularExpressions.Regex.IsMatch(id, @"^S-\d{8}-\d{6}-[0-9A-F]{4}$"), "session: name shape " + id);
        check(Launch.EaParams("Pleasantview", id) == "-worldFile:Pleasantview.sims3\" -editInGameMode:true -apexDirect -apexSession:" + id
              && Launch.EaParams(null) == "-editInGameMode:true -apexDirect", "session: the EA app's parameters carry the name last");
        var docs = Path.Combine(Path.GetTempPath(), "SessionTest-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            var apex = Path.Combine(docs, "Apex Radiance");
            Directory.CreateDirectory(Path.Combine(apex, "Logs"));
            Directory.CreateDirectory(Path.Combine(apex, "Crashes"));
            File.WriteAllText(Path.Combine(apex, "ApexRadiance_LOG.txt"), "Apex Radiance Log - started 2026-11-30 19:16:02\r\nSession      S-20261130-191602-AB12 (started by Apex Launcher)\r\n---\r\n");
            File.WriteAllText(Path.Combine(apex, "Logs", "2026-11-29_10-00-00_S-20261129-100000-0001.txt"), "x");
            check(CrashEvidence.SessionLog(apex, "S-20261130-191602-AB12") == Path.Combine(apex, "ApexRadiance_LOG.txt"), "session: the current log found by its header");
            check(CrashEvidence.SessionLog(apex, "S-20261129-100000-0001")?.EndsWith("_S-20261129-100000-0001.txt") == true, "session: an earlier log found in Logs");
            check(CrashEvidence.SessionLog(apex, "S-20200101-000000-FFFF") is null, "session: no log for an unknown name");
            File.WriteAllText(Path.Combine(apex, "Crashes", "Crash_S-20261129-100000-0001.txt"), "x");
            check(Session.CrashFileSince(docs, DateTime.Now.AddHours(1), "S-20261129-100000-0001") && !Session.CrashFileSince(docs, DateTime.Now.AddHours(1), "S-20200101-000000-FFFF"),
                "session: its own crash report counts, whatever its time");
        }
        finally { try { Directory.Delete(docs, true); } catch (IOException) { } }
    }

    // the game's captures in the zip, and a report's state read from its GitHub issue
    static void ReportsTests(Action<bool, string> check)
    {
        var docs = Path.Combine(Path.GetTempPath(), "ReportsTest-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            var root = GameCaptures.Root(docs);
            var a = Path.Combine(root, "2026-11-30 21-14-05 Recording");
            var b = Path.Combine(root, "2026-11-29 09-00-00 Light capture (2)");
            Directory.CreateDirectory(Path.Combine(a, "Textures"));
            Directory.CreateDirectory(b);
            File.WriteAllText(Path.Combine(a, "User notes.txt"), "Title: Kitchen dark\n\n" + Path.Combine(@"C:\Users", Environment.UserName, "x"));
            File.WriteAllBytes(Path.Combine(a, "Screenshot.png"), [1, 2, 3, 0, 255]);
            File.WriteAllBytes(Path.Combine(a, "Textures", "t.dds"), new byte[100]);
            var list = GameCaptures.List(docs);
            check(list.Count == 2 && list[0].Title == "Kitchen dark" && list[0].Kind == "Recording" && list[0].When == new DateTime(2026, 11, 30, 21, 14, 5)
                && list[0].Shot is not null && list[1].Kind == "Light capture" && list[1].Title == "", "reports: captures listed newest first with title, kind, time and picture");
            var zip = SendLogs.Zip(Path.Combine(docs, "out"), [], [], "head", [list[0]]);
            using (var z = System.IO.Compression.ZipFile.OpenRead(zip))
            {
                var names = z.Entries.Select(e => e.FullName).ToList();
                var png = z.GetEntry("captures/2026-11-30 21-14-05 Recording/Screenshot.png");
                using var r = new StreamReader(z.GetEntry("captures/2026-11-30 21-14-05 Recording/User notes.txt")!.Open());
                var notes = r.ReadToEnd();
                check(png?.Length == 5 && names.Contains("captures/2026-11-30 21-14-05 Recording/Textures/t.dds") && !notes.Contains(Environment.UserName, StringComparison.OrdinalIgnoreCase),
                    "reports: a ticked capture goes in whole, pictures unchanged and its text scrubbed");
            }
        }
        finally { try { Directory.Delete(docs, true); } catch (IOException) { } }

        static System.Text.Json.Nodes.JsonNode J(string s) => System.Text.Json.Nodes.JsonNode.Parse(s)!;
        static System.Text.Json.Nodes.JsonArray A(string s) => (System.Text.Json.Nodes.JsonArray)J(s);
        var open = J("{\"state\":\"open\",\"user\":{\"login\":\"relay-bot\"},\"labels\":[{\"name\":\"bug\"}],\"assignees\":[]}");
        check(SentReports.Read(open, A("[]")).State == "sent", "reports: a new issue is Sent");
        check(SentReports.Read(J("{\"state\":\"open\",\"user\":{\"login\":\"relay-bot\"},\"labels\":[{\"name\":\"seen\"}]}"), A("[]")).State == "seen"
            && SentReports.Read(J("{\"state\":\"open\",\"user\":{\"login\":\"relay-bot\"},\"assignees\":[{\"login\":\"loinyx\"}]}"), A("[]")).State == "seen", "reports: the seen label or an assignee is Seen");
        check(SentReports.Read(J("{\"state\":\"open\",\"user\":{\"login\":\"relay-bot\"},\"labels\":[{\"name\":\"send-logs\"},{\"name\":\"unsure\"},{\"name\":\"lighting\"}]}"), A("[]")).State == "sent",
            "reports: the relay's own labels and other labels are not Seen");
        check(SentReports.SeenOf(A("[{\"event\":\"labeled\",\"label\":{\"name\":\"unsure\"},\"created_at\":\"2026-11-30T10:00:00Z\"},{\"event\":\"labeled\",\"label\":{\"name\":\"seen\"},\"created_at\":\"2026-11-30T11:00:00Z\"}]"))
            == new DateTime(2026, 11, 30, 11, 0, 0, DateTimeKind.Utc), "reports: Seen dates from the seen label, not the relay's labels");
        var bot = A("[{\"author_association\":\"OWNER\",\"user\":{\"login\":\"relay-bot\"},\"body\":\"files\"}]");
        check(SentReports.Read(open, bot).State == "sent", "reports: the relay's own comment is not an answer");
        var dev = SentReports.Read(open, A("[{\"author_association\":\"MEMBER\",\"user\":{\"login\":\"loinyx\"},\"created_at\":\"2026-11-30T12:00:00Z\",\"body\":\"> quote\\n**Thanks**, see [the fix](https://x)\"}]"));
        check(dev.State == "answered" && dev.By == "loinyx" && dev.Reply == "Thanks, see the fix" && dev.At == new DateTime(2026, 11, 30, 12, 0, 0, DateTimeKind.Utc), "reports: a developer's comment is Answered, its text plain: " + dev.Reply);
        check(SentReports.Read(J("{\"state\":\"closed\",\"state_reason\":\"completed\"}"), A("[]")).State == "fixed"
            && SentReports.Read(J("{\"state\":\"closed\",\"state_reason\":\"not_planned\"}"), A("[]")).State == "notplanned", "reports: a closed issue is Fixed or Not planned");
        check(SentReports.ApiOf("https://github.com/loinyx/Sims3-ApexRadiance/issues/42") == "https://api.github.com/repos/loinyx/Sims3-ApexRadiance/issues/42"
            && SentReports.ApiOf("https://evil.test/loinyx/x/issues/1") is null, "reports: only a GitHub issue address is read");
        check(SendLogs.CulpritOf(["Apex Radiance 4.2.0 crash report", "Exception C0000005 at 1A2B3C4D ApexRadiance.asi+0x1F00, reading 00000000"]) == "apex"
            && SendLogs.CulpritOf(["Exception C0000005 at 0FF00010 ts3native.asi+0x10"]) == "modernization"
            && SendLogs.CulpritOf(["Exception C0000005 at 00401000 TS3W.exe+0x1000"]) is null
            && SendLogs.CulpritOf(["Exception C0000005 at 0BAD0000 (private memory)"]) is null, "reports: the crash's module names the mod to send to, or none");
    }

    sealed class Fake(Func<HttpRequestMessage, (HttpStatusCode, string)> f) : HttpMessageHandler
    {
        public List<(string Method, string Url, string? Auth, long? Len)> Seen = new();
        public List<string?> Amz = new();
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage r, CancellationToken ct)
        {
            Seen.Add((r.Method.Method, r.RequestUri!.ToString(), r.Headers.Authorization?.Parameter, r.Content?.Headers.ContentLength));
            Amz.Add(r.Headers.TryGetValues("x-amz-checksum-sha256", out var av) ? av.First() : null);
            var (c, b) = f(r);
            if (c == 0) throw new HttpRequestException("down");
            return Task.FromResult(new HttpResponseMessage(c) { Content = new StringContent(b, Encoding.UTF8, "application/json") });
        }
    }

    static RelayClient Client(Fake h) => new(new HttpClient(h), "https://relay.test/");

    static void Relay(Action<bool, string> check)
    {
        var dir = Path.Combine(Path.GetTempPath(), "SendLogsTest-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(dir);
        try
        {
            var zip = Path.Combine(dir, "report-1.zip");
            File.WriteAllBytes(zip, new byte[1234]);
            // status mapping on /v1/reports
            foreach (var (code, body, want, retry) in new[] {
                (401, "{}", RelayError.LoginExpired, 0), (403, "{\"error\":\"banned\"}", RelayError.Banned, 0), (403, "{\"error\":\"account_too_new\"}", RelayError.AccountTooNew, 0),
                (413, "{}", RelayError.TooLarge, 0), (429, "{\"retry_after_s\":42}", RelayError.RateLimited, 42), (503, "{}", RelayError.Capacity, 0), (422, "{\"error\":\"invalid_zip\"}", RelayError.InvalidZip, 0), (500, "x", RelayError.Other, 0) })
            {
                var r = Client(new Fake(_ => ((HttpStatusCode)code, body))).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult();
                check(r.Error == want && r.RetryAfterS == retry && !r.Ok && RelayText.For(want).Length > 10, $"relay: HTTP {code} -> {want}");
            }
            var down = Client(new Fake(_ => (0, ""))).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(down.Error == RelayError.Network, "relay: network failure -> Network");
            // happy path: create, PUT with exact length, complete
            var h = new Fake(r => r.RequestUri!.AbsolutePath switch
            {
                "/v1/reports" => (HttpStatusCode.OK, "{\"report_id\":\"r1\",\"upload_url\":\"https://up.test/x\",\"upload_expires_at\":\"2030-01-01T00:00:00Z\"}"),
                "/x" => (HttpStatusCode.OK, ""),
                _ => (HttpStatusCode.OK, "{\"issue_url\":\"https://github.com/o/r/issues/9\",\"report_id\":\"r1\"}"),
            });
            var ok = Client(h).Send("tok", "modernization", "T", "B", zip).GetAwaiter().GetResult();
            check(ok.Ok && ok.Value!.IssueUrl.EndsWith("/issues/9") && ok.Value.ReportId == "r1", "relay: send returns report id and issue link");
            check(h.Seen.Count == 3 && h.Seen[1].Method == "PUT" && h.Seen[1].Len == 1234 && h.Seen[0].Auth == "tok" && h.Seen[2].Url == "https://relay.test/v1/reports/r1/complete", "relay: PUT carries the exact length, create and complete carry the token");
            // login: pending, pending, then signed in; banned and expired end it
            var n = 0;
            var login = Client(new Fake(_ => ++n < 3 ? (HttpStatusCode.Accepted, "{}") : (HttpStatusCode.OK, "{\"session_token\":\"s\",\"user\":{\"provider\":\"discord\",\"id\":\"1\",\"name\":\"Jo\"},\"expires_at\":\"2099-01-01T00:00:00Z\"}")));
            var ls = login.WaitLogin(new LoginStart("u", "p", 1), default, _ => Task.CompletedTask).GetAwaiter().GetResult();
            check(ls.Ok && ls.Value!.User.Name == "Jo" && n == 3, "relay: login polls until signed in");
            check(Client(new Fake(_ => (HttpStatusCode.Forbidden, "{\"error\":\"account_too_new\"}"))).PollOnce("p").GetAwaiter().GetResult().Error == RelayError.AccountTooNew, "relay: poll 403 account_too_new");
            check(Client(new Fake(_ => (HttpStatusCode.Gone, ""))).PollOnce("p").GetAwaiter().GetResult().Error == RelayError.LoginExpired, "relay: poll 410 -> login expired");
            // DPAPI round trip: not plain text on disk, same session back, expired = null
            var f = Path.Combine(dir, "s.bin");
            var s0 = new RelaySession("secret-token-xyz", new RelayUser("github", "7", "Jo"), DateTime.UtcNow.AddDays(1));
            RelaySessionStore.Save(s0, f);
            var raw = Encoding.UTF8.GetString(File.ReadAllBytes(f));
            var back = RelaySessionStore.Load(f);
            check(!raw.Contains("secret-token-xyz") && back is { Token: "secret-token-xyz", User: { Name: "Jo", Provider: "github" } }, "relay: DPAPI session round trip, token not in the file");
            RelaySessionStore.Save(s0 with { ExpiresAt = DateTime.UtcNow.AddMinutes(-1) }, f);
            check(RelaySessionStore.Load(f) is null, "relay: an expired session is not loaded");
            File.WriteAllText(f, "garbage");
            check(RelaySessionStore.Load(f) is null, "relay: a damaged session file is ignored");
            // fallback: zip untouched, Explorer + prefilled issue opened, no personal name
            var opened = new List<(string, string?)>();
            var url = SendLogsFallback.Run("o/r", zip, "GPU: x " + Environment.UserName, (a, b) => opened.Add((a, b)));
            check(File.Exists(zip) && opened.Count == 2 && opened[0].Item1 == "explorer.exe" && opened[0].Item2!.Contains(zip) && opened[1].Item1 == url && url.StartsWith("https://github.com/o/r/issues/new?"), "relay: fallback keeps the zip and opens Explorer and the prefilled issue");
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }

    sealed class FakeCaptcha(params CaptchaOutcome[] answers) : ICaptcha
    {
        public List<(string Url, bool Retry)> Asked = new();
        public Task<CaptchaOutcome> Solve(string url, bool retry, CancellationToken ct) { Asked.Add((url, retry)); return Task.FromResult(answers[Math.Min(Asked.Count, answers.Length) - 1]); }
    }

    static void CaptchaTests(Action<bool, string> check)
    {
        var dir = Path.Combine(Path.GetTempPath(), "SendLogsTest-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(dir);
        try
        {
            var zip = Path.Combine(dir, "r.zip");
            File.WriteAllBytes(zip, new byte[10]);
            // relay: 428 without a token; 403 captcha_failed for token "bad"; ok for "good"
            string? lastBody = null;
            Fake Relay() => new(r =>
            {
                if (r.RequestUri!.AbsolutePath == "/v1/reports")
                {
                    var b = r.Content!.ReadAsStringAsync().GetAwaiter().GetResult(); lastBody = b;
                    if (!b.Contains("captcha_token")) return ((HttpStatusCode)428, "{\"error\":\"captcha_required\"}");
                    if (b.Contains("\"bad\"")) return (HttpStatusCode.Forbidden, "{\"error\":\"captcha_failed\"}");
                    return (HttpStatusCode.OK, "{\"report_id\":\"r1\",\"upload_url\":\"https://up.test/x\"}");
                }
                return r.RequestUri.AbsolutePath == "/x" ? (HttpStatusCode.OK, "") : (HttpStatusCode.OK, "{\"issue_url\":\"https://github.com/o/r/issues/1\",\"report_id\":\"r1\"}");
            });
            var cap = new FakeCaptcha(new CaptchaOutcome("good"));
            var ok = Captcha.Send(Client(Relay()), cap, "t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(ok.Ok && cap.Asked.Count == 1 && cap.Asked[0] == ("https://relay.test/v1/captcha", false) && lastBody!.Contains("\"captcha_token\":\"good\""), "captcha: 428 -> captcha page -> retry with the token succeeds");
            var cap2 = new FakeCaptcha(new CaptchaOutcome("bad"), new CaptchaOutcome("good"));
            var ok2 = Captcha.Send(Client(Relay()), cap2, "t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(ok2.Ok && cap2.Asked.Count == 2 && cap2.Asked[1].Retry, "captcha: captcha_failed allows one more try (marked as a retry)");
            var cap3 = new FakeCaptcha(new CaptchaOutcome("bad"));
            var bad = Captcha.Send(Client(Relay()), cap3, "t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(bad.Error == RelayError.CaptchaFailed && cap3.Asked.Count == 2, "captcha: a second bad token ends with captcha_failed after two tries");
            var cancel = Captcha.Send(Client(Relay()), new FakeCaptcha(new CaptchaOutcome(null)), "t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(cancel.Error == RelayError.Cancelled && File.Exists(zip), "captcha: cancel ends the send and keeps the zip");
            var none = Captcha.Send(Client(Relay()), new FakeCaptcha(new CaptchaOutcome(null, true)), "t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(none.Error == RelayError.CaptchaUnavailable && File.Exists(zip), "captcha: no WebView2 runtime -> CaptchaUnavailable (the caller opens the GitHub issue fallback)");
            check(Captcha.SameOrigin("https://relay.test/", "https://relay.test/v1/captcha") && Captcha.SameOrigin("https://relay.test", "https://RELAY.test:443/x")
                && !Captcha.SameOrigin("https://relay.test", "https://evil.test/v1/captcha") && !Captcha.SameOrigin("https://relay.test", "http://relay.test/") && !Captcha.SameOrigin("https://relay.test", "https://relay.test:8443/")
                && !Captcha.SameOrigin("https://relay.test", "https://relay.test.evil.test/") && !Captcha.SameOrigin("https://relay.test", null), "captcha: only the relay's own origin is accepted");
            check(Captcha.TokenFrom("{\"captcha_token\":\"abc\"}") == "abc" && Captcha.TokenFrom("nope") is null && Captcha.TokenFrom("{\"x\":1}") is null && Captcha.TokenFrom(null) is null, "captcha: token read from the page's message, junk ignored");
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }

    // the relay's final contract (send-logs-relay docs/api.md)
    static void ContractTests(Action<bool, string> check)
    {
        var dir = Path.Combine(Path.GetTempPath(), "SendLogsTest-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(dir);
        try
        {
            var zip = Path.Combine(dir, "r.zip");
            File.WriteAllBytes(zip, new byte[500]);
            string create(bool dup) => "{\"report_id\":\"r9\",\"upload_url\":\"https://up.test/x\",\"upload_expires_at\":1,\"upload_headers\":{\"Content-Length\":\"500\",\"x-amz-checksum-sha256\":\"QUJD\"}" + (dup ? ",\"duplicate\":true" : "") + "}";
            var done = "{\"issue_url\":\"https://github.com/o/r/issues/5\",\"report_id\":\"r9\"}";
            // 1. the PUT carries the relay's headers as given (base64 checksum, its length)
            var h = new Fake(r => r.RequestUri!.AbsolutePath == "/v1/reports" ? (HttpStatusCode.OK, create(false)) : r.RequestUri.AbsolutePath == "/x" ? (HttpStatusCode.OK, "") : (HttpStatusCode.OK, done));
            var ok = Client(h).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(ok.Ok && !ok.Value!.Duplicate && h.Amz[1] == "QUJD" && h.Seen[1].Len == 500, "relay: PUT sends upload_headers as given (x-amz-checksum-sha256, Content-Length)");
            // 2. duplicate: complete is still called, flag carried
            var hd = new Fake(r => r.RequestUri!.AbsolutePath == "/v1/reports" ? (HttpStatusCode.OK, create(true)) : r.RequestUri.AbsolutePath == "/x" ? (HttpStatusCode.OK, "") : (HttpStatusCode.OK, done));
            var dd = Client(hd).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(dd.Ok && dd.Value!.Duplicate && dd.Value.IssueUrl.EndsWith("/issues/5") && hd.Seen.Last().Url.EndsWith("/v1/reports/r9/complete"), "relay: duplicate:true still calls complete and returns the existing issue link flagged");
            // 3. complete 502 issue_failed: one retry after a wait, then ok; two in a row = IssueFailed; 404 = NotFound
            int completes = 0, waits = 0;
            RelayClient WithComplete(Func<int, (HttpStatusCode, string)> f) { completes = 0; waits = 0; var c = Client(new Fake(r => r.RequestUri!.AbsolutePath == "/v1/reports" ? (HttpStatusCode.OK, create(false)) : r.RequestUri.AbsolutePath == "/x" ? (HttpStatusCode.OK, "") : f(++completes))); c.RetryDelay = _ => { waits++; return Task.CompletedTask; }; return c; }
            var r1 = WithComplete(n => n == 1 ? (HttpStatusCode.BadGateway, "{\"error\":\"issue_failed\"}") : (HttpStatusCode.OK, done)).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(r1.Ok && completes == 2 && waits == 1, "relay: complete 502 issue_failed retried once after a wait");
            var r2 = WithComplete(_ => (HttpStatusCode.BadGateway, "{\"error\":\"issue_failed\"}")).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(r2.Error == RelayError.IssueFailed && completes == 2, "relay: a second 502 stops with IssueFailed (two completes only)");
            var r3 = WithComplete(_ => (HttpStatusCode.NotFound, "{\"error\":\"not_found\"}")).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(r3.Error == RelayError.NotFound && completes == 1, "relay: complete 404 -> NotFound, no retry");
            // 4. a 429 is never retried (each one is a strike) and shows retry_after_s only; also through the captcha path
            var calls = 0;
            var h429 = new Fake(_ => { calls++; return ((HttpStatusCode)429, "{\"error\":\"rate_limited\",\"retry_after_s\":600}"); });
            var r4 = Captcha.Send(Client(h429), new FakeCaptcha(new CaptchaOutcome("x")), "t", "apex", "T", "B", zip).GetAwaiter().GetResult();
            check(r4.Error == RelayError.RateLimited && r4.RetryAfterS == 600 && calls == 1, "relay: 429 is sent once, never retried, retry_after_s kept");
            // S3 refusing the PUT is an upload failure, not a ban
            var h403 = new Fake(r => r.RequestUri!.AbsolutePath == "/v1/reports" ? (HttpStatusCode.OK, create(false)) : (HttpStatusCode.Forbidden, "<Error/>"));
            check(Client(h403).Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult().Error == RelayError.UploadFailed, "relay: a refused S3 PUT is UploadFailed");
            // 5. poll: expires_at is a ms epoch number
            var poll = Client(new Fake(_ => (HttpStatusCode.OK, "{\"session_token\":\"s\",\"user\":{\"provider\":\"github\",\"id\":\"1\",\"name\":\"Jo\"},\"expires_at\":4102444800000}"))).PollOnce("p").GetAwaiter().GetResult();
            check(poll.Ok && poll.Value is { } sv && sv.ExpiresAt.Year == 2100, "relay: poll expires_at as a ms epoch");
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }
}
