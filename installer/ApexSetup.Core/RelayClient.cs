using System.Net;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;

namespace ApexSetup;

// Send logs relay: login (Discord or GitHub), then the report zip is uploaded and the relay opens the issue.
// The relay is private infra run by the Apex Radiance / Sims 3 Modernization maintainers; the API is fixed (docs/features/launcher/health.md).
public sealed record RelayUser(string Provider, string Id, string Name);
public sealed record RelaySession(string Token, RelayUser User, DateTime ExpiresAt);

public enum RelayError { None, LoginExpired, Banned, AccountTooNew, TooLarge, RateLimited, Capacity, InvalidZip, Network, CaptchaRequired, CaptchaFailed, CaptchaUnavailable, Cancelled, UploadFailed, IssueFailed, NotFound, Other }
// Value null with Ok = still pending (PollOnce only); RetryAfterS is the relay's retry_after_s
public sealed record RelayResult<T>(T? Value, RelayError Error = RelayError.None, int RetryAfterS = 0, string? Detail = null)
{
    public bool Ok => Error == RelayError.None;
}
public sealed record LoginStart(string LoginUrl, string PollId, int IntervalS);
public sealed record ReportDone(string ReportId, string IssueUrl, bool Duplicate = false);

public sealed class RelayClient(HttpClient http, string baseUrl)
{
    public string BaseUrl => _base;
    public const string DefaultBaseUrl = "https://reports.pantonial.dev"; // the one setting: LauncherSettings.RelayUrl overrides it

    readonly string _base = baseUrl.TrimEnd('/');

    // expires_at is a ms epoch number (a text date is accepted too)
    static DateTime ExpiresAt(JsonNode? n)
    {
        try
        {
            if (n is JsonValue v && v.TryGetValue<long>(out var ms)) return DateTimeOffset.FromUnixTimeMilliseconds(ms).UtcDateTime;
            if (n is JsonValue t && t.TryGetValue<string>(out var s) && DateTime.TryParse(s, null, System.Globalization.DateTimeStyles.RoundtripKind, out var d)) return d.ToUniversalTime();
        }
        catch (Exception e) when (e is ArgumentOutOfRangeException or InvalidOperationException or FormatException) { }
        return DateTime.UtcNow.AddDays(1);
    }

    static string Err(JsonNode? n) { try { return n?["error"]?.GetValue<string>() ?? ""; } catch (InvalidOperationException) { return ""; } }
    static int Retry(JsonNode? n) { try { return n?["retry_after_s"]?.GetValue<int>() ?? 0; } catch (Exception e) when (e is InvalidOperationException or FormatException) { return 0; } }

    static async Task<(HttpStatusCode Code, JsonNode? Json)> Call(HttpClient http, HttpRequestMessage req, CancellationToken ct)
    {
        using var r = await http.SendAsync(req, ct).ConfigureAwait(false);
        var text = await r.Content.ReadAsStringAsync(ct).ConfigureAwait(false);
        JsonNode? j = null;
        try { if (text.Length > 0) j = JsonNode.Parse(text); } catch (System.Text.Json.JsonException) { }
        return (r.StatusCode, j);
    }

    // maps the failure statuses; null = success
    static RelayResult<T>? Fail<T>(HttpStatusCode code, JsonNode? j) => (int)code switch
    {
        401 => new(default, RelayError.LoginExpired),
        403 => new(default, Err(j) switch { "account_too_new" => RelayError.AccountTooNew, "captcha_failed" => RelayError.CaptchaFailed, "banned" => RelayError.Banned, _ => RelayError.Other }), // (a firewall page is no ban)
        428 => new(default, RelayError.CaptchaRequired),
        413 => new(default, RelayError.TooLarge),
        422 => new(default, RelayError.InvalidZip, Detail: Err(j)),
        429 => new(default, RelayError.RateLimited, Retry(j)),
        503 => new(default, RelayError.Capacity),
        >= 200 and < 300 => null,
        _ => new(default, RelayError.Other, Detail: $"HTTP {(int)code} {Err(j)}"),
    };

    static async Task<RelayResult<T>> Guard<T>(Func<Task<RelayResult<T>>> f)
    {
        try { return await f().ConfigureAwait(false); }
        catch (Exception e) when (e is HttpRequestException or TaskCanceledException or IOException or InvalidOperationException) { return new(default, RelayError.Network, Detail: e.Message); }
    }

    HttpRequestMessage Req(HttpMethod m, string path, JsonNode? body = null, string? token = null)
    {
        var r = new HttpRequestMessage(m, _base + path);
        if (body is not null) r.Content = new StringContent(body.ToJsonString(), Encoding.UTF8, "application/json");
        if (token is not null) r.Headers.Authorization = new AuthenticationHeaderValue("Bearer", token);
        return r;
    }

    public Task<RelayResult<LoginStart>> Start(string provider, CancellationToken ct = default) => Guard(async () =>
    {
        var (c, j) = await Call(http, Req(HttpMethod.Post, "/v1/auth/start", new JsonObject { ["provider"] = provider }), ct);
        if (Fail<LoginStart>(c, j) is { } f) return f;
        return j?["login_url"]?.GetValue<string>() is { } u && j["poll_id"]?.GetValue<string>() is { } id
            ? new(new LoginStart(u, id, Math.Clamp(j["poll_interval_s"]?.GetValue<int>() ?? 2, 1, 30)))
            : new(default, RelayError.Other, Detail: "bad auth/start answer");
    });

    public Task<RelayResult<RelaySession>> PollOnce(string pollId, CancellationToken ct = default) => Guard(async () =>
    {
        var (c, j) = await Call(http, Req(HttpMethod.Get, "/v1/auth/poll?poll_id=" + Uri.EscapeDataString(pollId)), ct);
        if (c == HttpStatusCode.Accepted) return new(default);
        if (c == HttpStatusCode.Gone) return new(default, RelayError.LoginExpired);
        if (Fail<RelaySession>(c, j) is { } f) return f;
        var u = j?["user"];
        if (j?["session_token"]?.GetValue<string>() is not { } t || u?["provider"]?.GetValue<string>() is not { } p || u["name"]?.GetValue<string>() is not { } n)
            return new(default, RelayError.Other, Detail: "bad auth/poll answer");
        var exp = ExpiresAt(j["expires_at"]);
        return new(new RelaySession(t, new RelayUser(p, u["id"]?.ToString() ?? "", n), exp));
    });

    // polls until signed in, failed or cancelled; delay is injectable for tests
    public async Task<RelayResult<RelaySession>> WaitLogin(LoginStart s, CancellationToken ct = default, Func<TimeSpan, Task>? delay = null)
    {
        delay ??= t => Task.Delay(t, ct);
        while (true)
        {
            var r = await PollOnce(s.PollId, ct);
            if (!r.Ok || r.Value is not null) return r;
            try { await delay(TimeSpan.FromSeconds(s.IntervalS)); } catch (OperationCanceledException) { return new(default, RelayError.LoginExpired, Detail: "cancelled"); } // (the sign-in window ran out, or was closed)
        }
    }

    public Task<RelayResult<bool>> SignOut(string token, CancellationToken ct = default) => Guard(async () =>
    {
        var (c, j) = await Call(http, Req(HttpMethod.Delete, "/v1/session", token: token), ct);
        return Fail<bool>(c, j) ?? new(true);
    });

    // a test kit's answer for one of the player's own reports: the relay comments on the issue and sets kit-works or kit-fails
    public Task<RelayResult<bool>> KitFeedback(string token, int report, JsonObject body, CancellationToken ct = default) => Guard(async () =>
    {
        var (c, j) = await Call(http, Req(HttpMethod.Post, $"/me/reports/{report}/feedback", body, token), ct);
        return Fail<bool>(c, j) ?? new(true);
    });

    public static string Sha256(string file)
    {
        using var f = File.OpenRead(file);
        return Convert.ToHexString(SHA256.HashData(f)).ToLowerInvariant();
    }

    // between the two tries of a complete that answered 502 issue_failed (tests set it to no wait)
    public Func<TimeSpan, Task> RetryDelay { get; set; } = t => Task.Delay(t);

    // create the report, PUT the zip with exactly the headers the relay signed, complete it. A 429 is never retried here: each one is a strike.
    public Task<RelayResult<ReportDone>> Send(string token, string target, string title, string body, string zip, CancellationToken ct = default, string? captchaToken = null, IProgress<long>? sent = null) => Guard(async () =>
    {
        var size = new FileInfo(zip).Length;
        var sha = await Task.Run(() => Sha256(zip), ct).ConfigureAwait(false); // (up to 24 MB: never on the caller's (UI) thread)
        var (c, j) = await Call(http, Req(HttpMethod.Post, "/v1/reports", new JsonObject { ["target"] = target, ["title"] = title, ["body"] = body, ["size_bytes"] = size, ["sha256"] = sha }.With(captchaToken), token), ct);
        if (Fail<ReportDone>(c, j) is { } f) return f;
        if (j?["report_id"]?.GetValue<string>() is not { } id || j["upload_url"]?.GetValue<string>() is not { } up) return new(default, RelayError.Other, Detail: "bad reports answer");
        var duplicate = j["duplicate"] is JsonValue dv && dv.TryGetValue<bool>(out var dup) && dup;
        await using (var fs = File.OpenRead(zip))
        {
            using var put = new HttpRequestMessage(HttpMethod.Put, up) { Content = new StreamContent(sent is null ? fs : new Counted(fs, sent)) };
            var hasLength = false;
            // the relay's values as they are (Content-Length, x-amz-checksum-sha256 = base64 of the raw sha256): they are part of the S3 signature
            if (j["upload_headers"] is JsonObject uh)
                foreach (var (k, v) in uh)
                {
                    var val = v is JsonValue jv && jv.TryGetValue<string>(out var s) ? s : v?.ToString() ?? "";
                    if (k.Equals("Content-Length", StringComparison.OrdinalIgnoreCase) && long.TryParse(val, out var len)) { put.Content.Headers.ContentLength = len; hasLength = true; }
                    else if (!put.Headers.TryAddWithoutValidation(k, val)) put.Content.Headers.TryAddWithoutValidation(k, val);
                }
            if (!hasLength) put.Content.Headers.ContentLength = size;
            using var pr = await http.SendAsync(put, ct).ConfigureAwait(false);
            if (!pr.IsSuccessStatusCode) return new(default, RelayError.UploadFailed, Detail: $"HTTP {(int)pr.StatusCode}");
        }
        for (var tries = 0; ; tries++)
        {
            (c, j) = await Call(http, Req(HttpMethod.Post, $"/v1/reports/{Uri.EscapeDataString(id)}/complete", token: token), ct);
            if (c == HttpStatusCode.BadGateway && tries == 0) { await RetryDelay(TimeSpan.FromSeconds(3)); continue; } // issue_failed: safe to retry once
            if (c == HttpStatusCode.BadGateway) return new(default, RelayError.IssueFailed);
            if (c == HttpStatusCode.NotFound) return new(default, RelayError.NotFound);
            if (c == HttpStatusCode.Conflict) return new(default, RelayError.Other, Detail: Err(j));
            if (Fail<ReportDone>(c, j) is { } cf) return cf;
            return new(new ReportDone(j?["report_id"]?.GetValue<string>() ?? id, j?["issue_url"]?.GetValue<string>() ?? "", duplicate));
        }
    });
}

// The session token, encrypted with DPAPI (CurrentUser) in the launcher's settings dir.
public static class RelaySessionStore
{
    static string FilePath => Path.Combine(Paths.Data, "relay-session.bin");

    public static void Save(RelaySession s, string? file = null)
    {
        var json = new JsonObject { ["token"] = s.Token, ["provider"] = s.User.Provider, ["id"] = s.User.Id, ["name"] = s.User.Name, ["expires"] = s.ExpiresAt.ToString("o") }.ToJsonString();
        file ??= FilePath;
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllBytes(file, ProtectedData.Protect(Encoding.UTF8.GetBytes(json), null, DataProtectionScope.CurrentUser));
    }

    // null when missing, expired, or not readable by this Windows user
    public static RelaySession? Load(string? file = null)
    {
        try
        {
            file ??= FilePath;
            if (!File.Exists(file)) return null;
            var j = JsonNode.Parse(Encoding.UTF8.GetString(ProtectedData.Unprotect(File.ReadAllBytes(file), null, DataProtectionScope.CurrentUser)))!;
            var exp = DateTime.Parse((string)j["expires"]!, null, System.Globalization.DateTimeStyles.RoundtripKind).ToUniversalTime();
            return exp > DateTime.UtcNow ? new RelaySession((string)j["token"]!, new RelayUser((string)j["provider"]!, (string)j["id"]!, (string)j["name"]!), exp) : null;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or CryptographicException or System.Text.Json.JsonException or FormatException or NullReferenceException or InvalidOperationException) { return null; }
    }

    public static void Clear(string? file = null) { try { File.Delete(file ?? FilePath); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { } }
}

public static class RelayText
{
    // English text for a failure; the launcher translates it with T(text, retryAfterS)
    public static string For(RelayError e) => e switch
    {
        RelayError.LoginExpired => "Your sign-in has expired. Sign in again.",
        RelayError.Banned => "This account is not allowed to send reports.",
        RelayError.AccountTooNew => "This account is too new to send reports. Try again later or use another account.",
        RelayError.TooLarge => "The report is too large for the server.",
        RelayError.RateLimited => "Too many reports. Try again in {0}.", // ({0}: the wait in words, MainWindow.Wait)
        RelayError.Capacity => "The server is full right now. Try again later.",
        RelayError.InvalidZip => "The server rejected the report file.",
        RelayError.UploadFailed => "The upload of the report file failed. Try again later.",
        RelayError.IssueFailed => "The report was uploaded, but the server could not open the issue. Try again later.",
        RelayError.NotFound => "The server no longer has this report. Send it again.",
        RelayError.CaptchaRequired => "The server wants a quick human check first.",
        RelayError.CaptchaFailed => "The human check failed. Try again.",
        RelayError.CaptchaUnavailable => "The human check cannot open on this PC (the Microsoft WebView2 runtime is missing).",
        RelayError.Cancelled => "The human check was cancelled.",
        RelayError.Network => "The server could not be reached. Check your internet connection.",
        _ => "The server returned an unexpected answer.",
    };
}

static class JsonExt
{
    public static System.Text.Json.Nodes.JsonObject With(this System.Text.Json.Nodes.JsonObject o, string? captcha) { if (captcha is not null) o["captcha_token"] = captcha; return o; }
}

// The human check (Cloudflare Turnstile): the relay serves a page at /v1/captcha that posts {captcha_token} to the WebView2 host.
public sealed record CaptchaOutcome(string? Token, bool Unavailable = false);
public interface ICaptcha
{
    // retry = the last token was refused, so the window says so
    Task<CaptchaOutcome> Solve(string pageUrl, bool retry, CancellationToken ct);
}

public static class Captcha
{
    // a message counts only when its page is on the relay's own origin (scheme, host, port)
    public static bool SameOrigin(string relayBase, string? source) =>
        Uri.TryCreate(relayBase, UriKind.Absolute, out var a) && Uri.TryCreate(source, UriKind.Absolute, out var b)
        && a.Scheme == b.Scheme && string.Equals(a.Host, b.Host, StringComparison.OrdinalIgnoreCase) && a.Port == b.Port;

    // the page posts a JSON string {"captcha_token":"..."}
    public static string? TokenFrom(string? message)
    {
        try { return message is null ? null : JsonNode.Parse(message)?["captcha_token"]?.GetValue<string>() is { Length: > 0 } t ? t : null; }
        catch (Exception e) when (e is System.Text.Json.JsonException or InvalidOperationException) { return null; }
    }

    // Send; on 428 solve and retry once; on captcha_failed one more try, then give up. Cancel and a missing runtime end it (the zip stays).
    public static async Task<RelayResult<ReportDone>> Send(RelayClient relay, ICaptcha captcha, string session, string target, string title, string body, string zip, CancellationToken ct = default, IProgress<long>? sent = null)
    {
        var r = await relay.Send(session, target, title, body, zip, ct, sent: sent);
        for (var attempt = 0; attempt < 2 && r.Error is RelayError.CaptchaRequired or RelayError.CaptchaFailed; attempt++)
        {
            var o = await captcha.Solve(relay.BaseUrl + "/v1/captcha", attempt > 0, ct);
            if (o.Unavailable) return new(default, RelayError.CaptchaUnavailable);
            if (o.Token is null) return new(default, RelayError.Cancelled);
            r = await relay.Send(session, target, title, body, zip, ct, o.Token, sent);
        }
        return r;
    }
}

// the zip as the upload reads it, saying how many bytes have gone so far
sealed class Counted(Stream inner, IProgress<long> sent) : Stream
{
    long _done;
    public override bool CanRead => true;
    public override bool CanSeek => false;
    public override bool CanWrite => false;
    public override long Length => inner.Length;
    public override long Position { get => _done; set => throw new NotSupportedException(); }
    public override int Read(byte[] buffer, int offset, int count) => Note(inner.Read(buffer, offset, count));
    public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct = default) => Note(await inner.ReadAsync(buffer, ct).ConfigureAwait(false));
    public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken ct) => ReadAsync(buffer.AsMemory(offset, count), ct).AsTask();
    int Note(int n) { if (n > 0) sent.Report(_done += n); return n; }
    public override void Flush() { }
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();
    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
}
