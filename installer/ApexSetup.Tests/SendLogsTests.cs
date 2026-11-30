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
        var items = Enumerable.Range(0, 5).Select(i => new SendLogs.Item("p" + i, "f" + i, 10L * 1024 * 1024, DateTime.Now.AddMinutes(-i))).ToList();
        var (kept, dropped) = SendLogs.Fit(items);
        check(kept.Count == 4 && dropped.Count == 1 && dropped[0].Name == "f4", "send logs: the oldest file is dropped over 24 MB (each file counts at most its last 6 MB)");
        var url = SendLogs.IssueUrl("o/r", "title", new string('x', 20000) + "é &?", "bug");
        check(url.Length <= SendLogs.UrlCap && url.StartsWith("https://github.com/o/r/issues/new?title=title&body=") && url.EndsWith("&labels=bug"), $"send logs: URL capped ({url.Length})");
        Relay(check);
        CaptchaTests(check);
    }

    sealed class Fake(Func<HttpRequestMessage, (HttpStatusCode, string)> f) : HttpMessageHandler
    {
        public List<(string Method, string Url, string? Auth, long? Len)> Seen = new();
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage r, CancellationToken ct)
        {
            Seen.Add((r.Method.Method, r.RequestUri!.ToString(), r.Headers.Authorization?.Parameter, r.Content?.Headers.ContentLength));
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
}
