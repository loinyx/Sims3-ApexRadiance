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

public enum RelayError { None, LoginExpired, Banned, AccountTooNew, TooLarge, RateLimited, Capacity, InvalidZip, Network, Other }
// Value null with Ok = still pending (PollOnce only); RetryAfterS is the relay's retry_after_s
public sealed record RelayResult<T>(T? Value, RelayError Error = RelayError.None, int RetryAfterS = 0, string? Detail = null)
{
    public bool Ok => Error == RelayError.None;
}
public sealed record LoginStart(string LoginUrl, string PollId, int IntervalS);
public sealed record ReportDone(string ReportId, string IssueUrl);

public sealed class RelayClient(HttpClient http, string baseUrl)
{
    public const string DefaultBaseUrl = "https://send-logs.example.workers.dev"; // the one setting: LauncherSettings.RelayUrl overrides it (placeholder until the relay is deployed)

    readonly string _base = baseUrl.TrimEnd('/');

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
        403 => new(default, Err(j) == "account_too_new" ? RelayError.AccountTooNew : RelayError.Banned),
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
        var exp = DateTime.TryParse(j["expires_at"]?.GetValue<string>(), null, System.Globalization.DateTimeStyles.RoundtripKind, out var d) ? d.ToUniversalTime() : DateTime.UtcNow.AddDays(1);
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
            try { await delay(TimeSpan.FromSeconds(s.IntervalS)); } catch (OperationCanceledException) { return new(default, RelayError.Network, Detail: "cancelled"); }
        }
    }

    public Task<RelayResult<bool>> SignOut(string token, CancellationToken ct = default) => Guard(async () =>
    {
        var (c, j) = await Call(http, Req(HttpMethod.Delete, "/v1/session", token: token), ct);
        return Fail<bool>(c, j) ?? new(true);
    });

    public static string Sha256(string file)
    {
        using var f = File.OpenRead(file);
        return Convert.ToHexString(SHA256.HashData(f)).ToLowerInvariant();
    }

    // create the report, PUT the zip with its exact length, complete it
    public Task<RelayResult<ReportDone>> Send(string token, string target, string title, string body, string zip, CancellationToken ct = default) => Guard(async () =>
    {
        var size = new FileInfo(zip).Length;
        var (c, j) = await Call(http, Req(HttpMethod.Post, "/v1/reports", new JsonObject { ["target"] = target, ["title"] = title, ["body"] = body, ["size_bytes"] = size, ["sha256"] = Sha256(zip) }, token), ct);
        if (Fail<ReportDone>(c, j) is { } f) return f;
        if (j?["report_id"]?.GetValue<string>() is not { } id || j["upload_url"]?.GetValue<string>() is not { } up) return new(default, RelayError.Other, Detail: "bad reports answer");
        await using (var fs = File.OpenRead(zip))
        {
            using var put = new HttpRequestMessage(HttpMethod.Put, up) { Content = new StreamContent(fs) };
            put.Content.Headers.ContentLength = size;
            put.Content.Headers.ContentType = new MediaTypeHeaderValue("application/zip");
            var (pc, pj) = await Call(http, put, ct);
            if (Fail<ReportDone>(pc, pj) is { } pf) return pf;
        }
        (c, j) = await Call(http, Req(HttpMethod.Post, $"/v1/reports/{Uri.EscapeDataString(id)}/complete", token: token), ct);
        if (Fail<ReportDone>(c, j) is { } cf) return cf;
        return new(new ReportDone(j?["report_id"]?.GetValue<string>() ?? id, j?["issue_url"]?.GetValue<string>() ?? ""));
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
        RelayError.RateLimited => "Too many reports. Try again in {0} seconds.",
        RelayError.Capacity => "The server is full right now. Try again later.",
        RelayError.InvalidZip => "The server rejected the report file.",
        RelayError.Network => "The server could not be reached. Check your internet connection.",
        _ => "The server returned an unexpected answer.",
    };
}
