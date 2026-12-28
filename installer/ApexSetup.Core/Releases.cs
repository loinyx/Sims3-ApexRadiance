using System.IO.Compression;
using System.Net;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text.Json;

namespace ApexSetup;

// Size: bytes as the API reports them (0 when read from the release page)
public sealed record Asset(string Name, string Url, string? Sha256, long Size = 0);

// A failure Setup explains in the player's words: an English key with {n} arguments, translated by the UI (Message stays readable)
public sealed class SetupException(string key, params string[] args) : InvalidOperationException(string.Format(key, args))
{
    public string Key { get; } = key;
    public string[] Args { get; } = args;
}
public sealed record Release(string Repo, string Tag, IReadOnlyList<Asset> Assets, string? Body = null)
{
    public string Version => Tag.TrimStart('v', 'V');
    public Asset Find(Func<string, bool> match) =>
        Assets.FirstOrDefault(a => match(a.Name)) ?? throw new InvalidOperationException($"{Repo} {Tag}: asset not found (the release has: {string.Join(", ", Assets.Select(a => a.Name))})");
}

// Every download comes from the latest release of the project's own GitHub repository.
public static class Releases
{
    // the release notes (Markdown), for What's new
    static string? Body(JsonElement r) => r.TryGetProperty("body", out var b) && b.ValueKind == JsonValueKind.String ? b.GetString() : null;

    public const string Apex = "loinyx/Sims3-ApexRadiance";
    public const string S3ss = "sims3fiend/Sims3SettingsSetter";
    public const string Modernization = "rodneypantonial/sims3-modernization";
    public const string AsiLoader = "ThirteenAG/Ultimate-ASI-Loader";
    public const string Dxvk = "doitsujin/dxvk";
    public const string MonoPatcher = "LazyDuchess/MonoPatcher";

    // settable for the tests' stub handler
    public static HttpClient Http { get; set; } = MakeClient();

    static HttpClient MakeClient()
    {
        var h = new HttpClient { Timeout = TimeSpan.FromMinutes(5) };
        h.DefaultRequestHeaders.UserAgent.Add(new ProductInfoHeaderValue("ApexRadianceSetup", "1.0"));
        return h;
    }

    public static async Task<Release> LatestAsync(string repo, CancellationToken ct = default)
    {
        Exception? apiError = null;
        // short limits: a stalled request must not keep Setup "checking" for the client's 5 minutes
        using (var api = CancellationTokenSource.CreateLinkedTokenSource(ct))
        {
            api.CancelAfter(TimeSpan.FromSeconds(15));
            try { return Remember(await FromApiAsync(repo, api.Token)); }
            catch (Exception e) when (!ct.IsCancellationRequested) { apiError = e; } // the API allows 60 calls an hour per address; a portal may answer HTML
        }
        using var page = CancellationTokenSource.CreateLinkedTokenSource(ct);
        page.CancelAfter(TimeSpan.FromSeconds(20));
        try { return Recall(await FromPageAsync(repo, page.Token)); }
        catch (Exception) when (apiError is SetupException limit && !ct.IsCancellationRequested) { throw limit; } // (the page failing too: the limit is the news)
    }

    // The release page carries no notes: the ones the API gave for the same tag are kept and used then (GitHub limits the API
    // to 60 reads an hour per address, so a busy day falls back to the page)
    public static string NotesDir => Path.Combine(Paths.Data, "release-notes");
    static string NotesFile(string repo, string tag) => Path.Combine(NotesDir, repo.Replace('/', '_') + "_" + string.Concat(tag.Split(Path.GetInvalidFileNameChars())) + ".md");

    public static Release Remember(Release r)
    {
        if (r.Body is { Length: > 0 } body)
            try { Directory.CreateDirectory(NotesDir); Fs.WriteAtomic(NotesFile(r.Repo, r.Tag), body); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
        return r;
    }

    public static Release Recall(Release r)
    {
        if (r.Body is not null) return r;
        try { return File.Exists(NotesFile(r.Repo, r.Tag)) ? r with { Body = File.ReadAllText(NotesFile(r.Repo, r.Tag)) } : r; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); return r; }
    }

    // GitHub's answer to a refused API call: its rate limit (403 or 429 with no calls left) says when it opens again
    public static SetupException? RateLimit(System.Net.HttpStatusCode status, string? remaining, string? reset, DateTimeOffset now)
    {
        if (status is not (System.Net.HttpStatusCode.Forbidden or System.Net.HttpStatusCode.TooManyRequests) || remaining != "0") return null;
        var minutes = long.TryParse(reset, out var r) ? Math.Max(1, (long)Math.Ceiling((DateTimeOffset.FromUnixTimeSeconds(r) - now).TotalMinutes)) : 60;
        return new SetupException("GitHub's download limit was reached. Try again in {0} minutes.", minutes.ToString());
    }

    // a GET that is tried again on a server error (5xx) or a timeout: 3 tries, 1 s then 2 s apart; a refusal (4xx) fails at once
    public static TimeSpan BackoffUnit = TimeSpan.FromSeconds(1);
    // (from: the rest of a file, of which that many bytes are here)
    static async Task<HttpResponseMessage> GetAsync(string url, CancellationToken ct, long from = 0)
    {
        for (var i = 0; ; i++)
        {
            HttpResponseMessage? r = null;
            try
            {
                using var ask = new HttpRequestMessage(HttpMethod.Get, url);
                if (from > 0) ask.Headers.Range = new(from, null);
                r = await Http.SendAsync(ask, HttpCompletionOption.ResponseHeadersRead, ct);
                if ((int)r.StatusCode < 500 || i == 2) return r;
            }
            catch (Exception e) when (e is HttpRequestException or TaskCanceledException && !ct.IsCancellationRequested && i < 2) { }
            r?.Dispose();
            await Task.Delay(BackoffUnit * (i + 1), ct);
        }
    }

    static async Task<string> GetStringAsync(string url, CancellationToken ct)
    {
        using var r = await GetAsync(url, ct);
        if (RateLimit(r.StatusCode, Header(r, "X-RateLimit-Remaining"), Header(r, "X-RateLimit-Reset"), DateTimeOffset.UtcNow) is { } limit) throw limit;
        r.EnsureSuccessStatusCode();
        return await r.Content.ReadAsStringAsync(ct);
    }

    static string? Header(HttpResponseMessage r, string name) => r.Headers.TryGetValues(name, out var v) ? v.FirstOrDefault() : null;

    // The repo's recent published releases, newest first (drafts and prereleases left out); used when the latest one lacks
    // a file another edition needs. experimental: also the prereleases tagged -exp. (Sims 3 Modernization's test channel) and
    // -beta. (Apex Radiance's beta channel, that repo only)
    // (100: test kits, kit-<issue>-<rev> prereleases of the same repo, must not push the releases off the page)
    // (without the API: the newest ones of the public releases page)
    public static async Task<IReadOnlyList<Release>> RecentAsync(string repo, CancellationToken ct = default, bool experimental = false)
    {
        string json;
        using (var api = CancellationTokenSource.CreateLinkedTokenSource(ct))
        {
            api.CancelAfter(TimeSpan.FromSeconds(20));
            try { json = await GetStringAsync($"https://api.github.com/repos/{repo}/releases?per_page=100", api.Token); }
            // (the public page has no such limit; when it fails too, the limit is the news: an older edition's build may be in a
            // release the latest one does not show, and a failed experimental listing must change no channel)
            catch (Exception e) when (!ct.IsCancellationRequested)
            {
                try { return await RecentFromPageAsync(repo, experimental, ct); }
                catch (Exception p) when (!ct.IsCancellationRequested) { Engine.Log(p); }
                if (experimental || e is SetupException) throw;
                return new[] { await LatestAsync(repo, ct) };
            }
        }
        using var doc = JsonDocument.Parse(json);
        return doc.RootElement.EnumerateArray()
            .Where(r => !r.GetProperty("draft").GetBoolean()
                && (!r.GetProperty("prerelease").GetBoolean() || experimental && (IsExperimental(r.GetProperty("tag_name").GetString()!) || repo == Apex && IsBeta(r.GetProperty("tag_name").GetString()!))))
            .Select(r => new Release(repo, r.GetProperty("tag_name").GetString()!, r.GetProperty("assets").EnumerateArray().Select(a => new Asset(
                a.GetProperty("name").GetString()!,
                a.GetProperty("browser_download_url").GetString()!,
                a.TryGetProperty("digest", out var d) && d.GetString() is { } s && s.StartsWith("sha256:") ? s[7..] : null,
                a.TryGetProperty("size", out var z) ? z.GetInt64() : 0)).ToList(), Body(r)))
            .ToList();
    }

    // a test-channel tag: vX.Y.Z-exp.YYYYMMDD
    public static bool IsExperimental(string tagOrVersion) => tagOrVersion.Contains("-exp.", StringComparison.OrdinalIgnoreCase);

    // Apex Radiance's beta channel: prereleases tagged vX.Y.Z-beta.N
    public static bool IsBeta(string tagOrVersion) => tagOrVersion.Contains("-beta.", StringComparison.OrdinalIgnoreCase);

    // The Apex release to offer: on the beta channel the newest -beta. release when it is newer than the stable one, else the
    // stable one (recent null, the listing failed: the stable one)
    public static Release? PickApex(Release? stable, IEnumerable<Release>? recent, bool beta)
    {
        if (!beta || recent is null) return stable;
        var best = stable;
        foreach (var r in recent)
            if (IsBeta(r.Tag) && (best is null || Newer(r.Version, best.Version))) best = r;
        return best;
    }

    // Stable chosen with a beta installed that is ahead of the stable release: applying goes back to that release
    public static bool LeavingBeta(string? installed, string? latest, bool beta) =>
        !beta && installed is not null && latest is not null && IsBeta(installed) && !IsBeta(latest) && Newer(installed, latest);

    // a build made to try something: vX.Y.Z-dev.N or -test.N, never published as a release
    public static bool IsTestBuild(string version) =>
        version.Contains("-dev", StringComparison.OrdinalIgnoreCase) || version.Contains("-test", StringComparison.OrdinalIgnoreCase);

    // A channel chosen by hand with a test build installed, which is kept otherwise: applying puts in that channel's release
    public static bool LeavingTestBuild(string? installed, string? latest, bool chosen) =>
        chosen && installed is not null && latest is not null && IsTestBuild(installed);

    // a final release is newer than a prerelease of the same number (3.2.0 over 3.2.0-beta); of two -exp. builds of the same
    // number, the later date
    public static bool Newer(string? latest, string? installed)
    {
        static Version? V(string? s) => s is null ? null : Version.TryParse(s.Split('-', '+')[0], out var v) ? v : null;
        static bool Pre(string s) => s.IndexOfAny(new[] { '-', '+' }) >= 0;
        // the date, then a same-day build's number (-exp.YYYYMMDD.N; none = 0)
        static long Exp(string s)
        {
            if (!IsExperimental(s)) return -1;
            var p = s[(s.IndexOf("-exp.", StringComparison.OrdinalIgnoreCase) + 5)..].Split('+')[0].Split('.');
            return long.TryParse(p[0], out var d) ? d * 1000 + (p.Length > 1 && int.TryParse(p[1], out var k) ? Math.Clamp(k, 0, 999) : 0) : -1;
        }
        // a beta's build number (-beta.N; none = -1)
        static long Beta(string s) => IsBeta(s) && long.TryParse(s[(s.IndexOf("-beta.", StringComparison.OrdinalIgnoreCase) + 6)..].Split('+', '.')[0], out var n) ? n : -1;
        if (installed is null || V(latest) is not { } l) return false;
        return V(installed) is not { } i || l > i || l == i && Pre(installed) && !Pre(latest!) // a copy without a version is older than any release
            || l == i && Exp(latest!) > Exp(installed) && Exp(installed) >= 0
            || l == i && Beta(latest!) > Beta(installed) && Beta(installed) >= 0;
    }

    // The release page: /releases/latest redirects to the tag; expanded_assets lists each file with its SHA-256.
    static async Task<Release> FromPageAsync(string repo, CancellationToken ct)
    {
        using var latest = await GetAsync($"https://github.com/{repo}/releases/latest", ct);
        latest.EnsureSuccessStatusCode();
        // a repo without releases stays on /releases: no tag to read
        if (TagOf(latest.RequestMessage?.RequestUri) is not { } tag) throw new HttpRequestException($"{repo}: no published release");
        return await FromPageAsync(repo, tag, ct);
    }

    // The newest releases of the public page, each with its files: 3 prereleases (experimental) and 5 releases, which is where
    // an edition's build is found. The page filters by kind itself. Nothing found reads as a failure, not as "none exist": the
    // page may have changed, or a portal may have answered.
    static async Task<IReadOnlyList<Release>> RecentFromPageAsync(string repo, bool experimental, CancellationToken ct)
    {
        using var page = CancellationTokenSource.CreateLinkedTokenSource(ct);
        page.CancelAfter(TimeSpan.FromSeconds(20));
        async Task<List<string>> Tags(bool pre)
        {
            var html = await GetStringAsync($"https://github.com/{repo}/releases?q=prerelease%3A{(pre ? "true" : "false")}&expanded=true", page.Token);
            return System.Text.RegularExpressions.Regex.Matches(html, $@"href=""/{System.Text.RegularExpressions.Regex.Escape(repo)}/releases/tag/([^""?&#]+)""", System.Text.RegularExpressions.RegexOptions.IgnoreCase)
                .Select(m => Uri.UnescapeDataString(m.Groups[1].Value)).Distinct().ToList();
        }
        var tags = new List<string>();
        if (experimental) tags.AddRange((await Tags(true)).Where(t => IsExperimental(t) || repo == Apex && IsBeta(t)).Take(3));
        if (experimental && tags.Count == 0) throw new HttpRequestException($"{repo}: no test release found on the releases page");
        if (!(experimental && repo == Apex)) tags.AddRange((await Tags(false)).Take(5)); // (Apex's own stable release is read by itself)
        if (tags.Count == 0) throw new HttpRequestException($"{repo}: no release found on the releases page");
        return await Task.WhenAll(tags.Select(async t => Recall(await FromPageAsync(repo, t, page.Token))));
    }

    static async Task<Release> FromPageAsync(string repo, string tag, CancellationToken ct)
    {
        var html = await GetStringAsync($"https://github.com/{repo}/releases/expanded_assets/{Uri.EscapeDataString(tag)}", ct);
        var assets = new List<Asset>();
        foreach (var item in html.Split("<li"))
        {
            var href = System.Text.RegularExpressions.Regex.Match(item, $@"href=""(/{System.Text.RegularExpressions.Regex.Escape(repo)}/releases/download/[^""]+)""");
            if (!href.Success) continue;
            var sha = System.Text.RegularExpressions.Regex.Match(item, "sha256:([0-9a-f]{64})");
            var url = "https://github.com" + System.Net.WebUtility.HtmlDecode(href.Groups[1].Value);
            assets.Add(new Asset(Uri.UnescapeDataString(url[(url.LastIndexOf('/') + 1)..]), url, sha.Success ? sha.Groups[1].Value : null));
        }
        if (assets.Count == 0) throw new HttpRequestException($"{repo}: no release files found");
        return new Release(repo, tag, assets);
    }

    public static string? TagOf(Uri? landed) =>
        landed?.AbsolutePath.Split("/releases/tag/") is [_, { Length: > 0 } t] ? Uri.UnescapeDataString(t) : null;

    static async Task<Release> FromApiAsync(string repo, CancellationToken ct)
    {
        using var doc = JsonDocument.Parse(await GetStringAsync($"https://api.github.com/repos/{repo}/releases/latest", ct));
        var root = doc.RootElement;
        var assets = root.GetProperty("assets").EnumerateArray().Select(a => new Asset(
            a.GetProperty("name").GetString()!,
            a.GetProperty("browser_download_url").GetString()!,
            a.TryGetProperty("digest", out var d) && d.GetString() is { } s && s.StartsWith("sha256:") ? s[7..] : null,
            a.TryGetProperty("size", out var z) ? z.GetInt64() : 0)).ToList();
        return new Release(repo, root.GetProperty("tag_name").GetString()!, assets, Body(root));
    }

    // Downloads to a temp folder; checks GitHub's SHA-256 digest when the release has one.
    // A connection that breaks takes up the file where it stopped (3 tries), and a file that arrives damaged is fetched once
    // more: an install of several components is not lost to one dropped line. got: the bytes of each piece as it comes (below
    // zero when what came is thrown away).
    public static async Task<string> DownloadAsync(Asset a, string dir, CancellationToken ct = default, Action<long>? got = null)
    {
        Directory.CreateDirectory(dir);
        var file = Path.Combine(dir, a.Name);
        File.Delete(file);
        try { return await WholeAsync(a, file, got, ct); }
        catch { try { File.Delete(file); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { } throw; } // (no half file is left)
    }

    static async Task<string> WholeAsync(Asset a, string file, Action<long>? got, CancellationToken ct)
    {
        void Over() { got?.Invoke(-new FileInfo(file).Length); File.Delete(file); }
        var damaged = false;
        for (var broken = 0; ;)
        {
            using (var resp = await GetAsync(a.Url, ct, File.Exists(file) ? new FileInfo(file).Length : 0))
            {
                // (nothing past what is here: the line broke after the last byte, or the file changed; whole again)
                if (resp.StatusCode == HttpStatusCode.RequestedRangeNotSatisfiable && File.Exists(file)) { Over(); continue; }
                resp.EnsureSuccessStatusCode();
                if (resp.StatusCode != HttpStatusCode.PartialContent && File.Exists(file)) Over(); // (a server that does not take up a file sends it whole)
                try { await SaveAsync(a, resp, file, got, ct); }
                catch (Exception e) when (++broken < 3 && !ct.IsCancellationRequested && Engine.IsNetwork(e))
                {
                    Engine.Log(e);
                    await Task.Delay(BackoffUnit * broken, ct);
                    continue;
                }
            }
            if (a.Sha256 is not { } want || Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(file))).Equals(want, StringComparison.OrdinalIgnoreCase)) return file;
            if (damaged) throw new SetupException("The download of {0} is damaged. Try again. If it happens again, your antivirus or a proxy may be changing downloads.", a.Name);
            damaged = true;
            Over();
        }
    }

    static async Task SaveAsync(Asset a, HttpResponseMessage resp, string file, Action<long>? got, CancellationToken ct)
    {
        await using var s = await resp.Content.ReadAsStreamAsync(ct);
        await using var f = new FileStream(file, FileMode.Append);
        // HttpClient.Timeout stops at the headers: a body that stops coming fails after 60 s without data
        using var idle = CancellationTokenSource.CreateLinkedTokenSource(ct);
        var buf = new byte[81920];
        while (true)
        {
            idle.CancelAfter(TimeSpan.FromSeconds(60));
            int n;
            try { n = await s.ReadAsync(buf, idle.Token); }
            catch (OperationCanceledException) when (!ct.IsCancellationRequested) { throw new HttpRequestException($"{a.Name}: download stalled"); }
            if (n == 0) break;
            await f.WriteAsync(buf.AsMemory(0, n), ct);
            got?.Invoke(n);
        }
    }

    // one file out of a .tar.gz (DXVK's release format), e.g. "x32/d3d9.dll" under its top folder
    public static string ExtractFromTarGz(string tgz, string inner)
    {
        using var gz = new GZipStream(File.OpenRead(tgz), CompressionMode.Decompress);
        using var tar = new System.Formats.Tar.TarReader(gz);
        while (tar.GetNextEntry() is { } e)
            if (e.Name.Replace('\\', '/').EndsWith("/" + inner, StringComparison.OrdinalIgnoreCase) && e.DataStream is { } data)
            {
                var dir = tgz + ".d";
                Directory.CreateDirectory(dir);
                var file = Path.Combine(dir, Path.GetFileName(inner));
                using var f = File.Create(file);
                data.CopyTo(f);
                return file;
            }
        throw new InvalidDataException($"{Path.GetFileName(tgz)}: {inner} not found");
    }

    public static string Unzip(string zip)
    {
        var dir = zip + ".d";
        if (Directory.Exists(dir)) Directory.Delete(dir, true);
        ZipFile.ExtractToDirectory(zip, dir);
        CheckExtracted(zip, dir);
        return dir;
    }

    // every file of the zip there whole after extraction: one an antivirus took or emptied is a missing file (FileNotFoundException,
    // which the install reports as the antivirus), not a missing asset or an install without it
    public static void CheckExtracted(string zip, string dir)
    {
        using var z = ZipFile.OpenRead(zip);
        foreach (var e in z.Entries)
        {
            if (e.Name.Length == 0) continue; // (a folder)
            var f = Path.Combine(dir, e.FullName.Replace('/', Path.DirectorySeparatorChar));
            if (!File.Exists(f) || new FileInfo(f).Length != e.Length) throw new FileNotFoundException(null, f);
        }
    }
}

// What Apex Radiance's two channels offer, as GitHub last gave it. Kept apart, so a switch between them is a choice and not a
// new read of everything: GitHub's API allows 60 calls an hour per address, and a few switches used them up.
public sealed class ApexChannels
{
    static readonly TimeSpan KeptFor = TimeSpan.FromMinutes(10);
    Release? _stable;
    IReadOnlyList<Release>? _betas;
    long _stableAt, _betasAt;

    // why there are no betas to offer, null once they were read
    public Exception? BetaError { get; private set; }

    static bool Recent(long at) => at != 0 && Environment.TickCount64 - at < KeptFor.TotalMilliseconds;

    // the channel's answer is at hand: choosing it asks GitHub nothing
    public bool Known(bool beta) => _stable is not null && Recent(_stableAt) && (!beta || _betas is not null && Recent(_betasAt));

    // again: also what was read a moment ago. Throws when the stable release cannot be read (no internet); the betas alone
    // failing keeps the ones an earlier read gave, or is told in BetaError
    public async Task ReadAsync(bool beta, bool again = false, CancellationToken ct = default)
    {
        if (again || _stable is null || !Recent(_stableAt))
        {
            var before = _stableAt;
            try { (_stable, _stableAt) = (await Releases.LatestAsync(Releases.Apex, ct), Environment.TickCount64); }
            catch { if (_stableAt == before) _stable = null; throw; } // (not when another read answered meanwhile)
        }
        if (!beta || !again && _betas is not null && Recent(_betasAt)) return;
        try
        {
            _betas = (await Releases.RecentAsync(Releases.Apex, ct, experimental: true)).Where(r => Releases.IsBeta(r.Tag)).ToList();
            (_betasAt, BetaError) = (Environment.TickCount64, null);
            if (Offer(true) is { } r) Releases.Remember(r); // (its notes, for a day without the API)
        }
        catch (Exception e) when (!ct.IsCancellationRequested) { Engine.Log(e); BetaError = _betas is null ? e : null; }
    }

    // the release the channel offers now, null before the first read or without internet
    public Release? Offer(bool beta) => Releases.PickApex(_stable, _betas, beta);
}
