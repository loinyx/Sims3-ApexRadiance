// Apex Radiance's Stable and Beta channels against a made-up GitHub: how many calls a switch costs, the public page in place of
// the API, what is told when nothing answers, and the whole stable > beta > stable > beta round on a made-up game.
using System.IO.Compression;
using System.Net;
using System.Text;
using ApexSetup;

static class ChannelTests
{
    const string Repo = Releases.Apex, Stable = "v4.3.18", Beta = "v5.0.0-beta.3";

    // GitHub with a stable release, three betas and a test kit; what it refuses is switched on and off by the checks
    sealed class GitHub
    {
        public bool NoApi, NoPages, NoInternet;
        public int Api, Pages;
        public Func<string, byte[]>? Download;

        static HttpResponseMessage Ok(string text) => new(HttpStatusCode.OK) { Content = new StringContent(text) };
        static string Zip(string tag) => $"Apex-Radiance-{tag[1..]}-Manual-install.zip";
        static string Url(string tag) => $"https://github.com/{Repo}/releases/download/{tag}/{Zip(tag)}";
        string Sha(string tag) => Download is null ? new string('a', 64) : Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(Download(tag))).ToLowerInvariant();
        string Json(string tag, bool pre) =>
            $$"""{"tag_name":"{{tag}}","draft":false,"prerelease":{{(pre ? "true" : "false")}},"body":"notes of {{tag}}","assets":[{"name":"{{Zip(tag)}}","browser_download_url":"{{Url(tag)}}","digest":"sha256:{{Sha(tag)}}","size":5}]}""";

        public HttpClient Client() => new(new StubHandler((r, _) =>
        {
            if (NoInternet) throw new HttpRequestException("no internet");
            var u = r.RequestUri!;
            if (u.Host == "api.github.com")
            {
                Api++;
                if (NoApi)
                {
                    var no = new HttpResponseMessage(HttpStatusCode.Forbidden);
                    no.Headers.Add("X-RateLimit-Remaining", "0");
                    no.Headers.Add("X-RateLimit-Reset", DateTimeOffset.UtcNow.AddMinutes(37).ToUnixTimeSeconds().ToString());
                    return no;
                }
                return Ok(u.AbsolutePath.EndsWith("/latest") ? Json(Stable, false)
                    : "[" + string.Join(",", Json("kit-120-3", true), Json(Beta, true), Json("v5.0.0-beta.2", true), Json(Stable, false), Json("v4.3.17", false)) + "]");
            }
            if (Download is not null && u.AbsolutePath.Contains("/releases/download/"))
                return new(HttpStatusCode.OK) { Content = new ByteArrayContent(Download(u.AbsolutePath.Split('/')[^2])) };
            Pages++;
            if (NoPages) return new(HttpStatusCode.NotFound);
            if (u.AbsolutePath.EndsWith("/releases/latest"))
                return new(HttpStatusCode.OK) { RequestMessage = new(HttpMethod.Get, $"https://github.com/{Repo}/releases/tag/{Stable}"), Content = new StringContent("") };
            string Link(string tag) => $"<a href=\"/{Repo}/releases/tag/{tag}\">{tag}</a> <a href=\"/{Repo}/releases/tag/{tag}\">again</a>";
            if (u.AbsolutePath.EndsWith("/releases"))
                return Ok(u.Query.Contains("prerelease%3Atrue") ? Link("kit-120-3") + Link(Beta) + Link("v5.0.0-beta.2") : Link(Stable) + Link("v4.3.17"));
            var t = u.AbsolutePath.Split('/')[^1]; // (expanded_assets/<tag>)
            return Ok($"<ul><li><a href=\"/{Repo}/releases/download/{t}/{Zip(t)}\">zip</a> sha256:{Sha(t)}</li></ul>");
        }));
    }

    public static void Run(Action<bool, string> check)
    {
        var (http, unit, data) = (Releases.Http, Releases.BackoffUnit, Paths.LocalAppData);
        var top = Directory.CreateTempSubdirectory("ApexChannelTest-").FullName;
        Paths.LocalAppData = Path.Combine(top, "local");
        Releases.BackoffUnit = TimeSpan.FromMilliseconds(1);
        try
        {
            Calls(check).GetAwaiter().GetResult();
            Pages(check).GetAwaiter().GetResult();
            Nothing(check).GetAwaiter().GetResult();
            Round(check, top).GetAwaiter().GetResult();
        }
        finally
        {
            (Releases.Http, Releases.BackoffUnit, Paths.LocalAppData) = (http, unit, data);
            Directory.Delete(top, true);
        }
        check(Releases.LeavingTestBuild("5.0.0-dev.7", "4.3.18", true) && Releases.LeavingTestBuild("5.0.0-test.2", "5.0.0-beta.3", true)
              && !Releases.LeavingTestBuild("5.0.0-dev.7", "4.3.18", false) && !Releases.LeavingTestBuild("4.3.17", "4.3.18", true)
              && !Releases.LeavingTestBuild("5.0.0-beta.2", "4.3.18", true) && !Releases.LeavingTestBuild("5.0.0-dev.7", null, true),
              "channel: chosen by hand it replaces a test build, which is kept otherwise; never a beta or a release");
    }

    // the four switches that used up GitHub's 60 calls an hour
    static async Task Calls(Action<bool, string> check)
    {
        var web = new GitHub();
        Releases.Http = web.Client();
        var a = new ApexChannels();
        check(a.Offer(false) is null && a.Offer(true) is null && !a.Known(false), "channel: nothing is offered before the first read");
        await a.ReadAsync(beta: false, again: true);
        check(a.Offer(false)?.Tag == Stable && web.Api == 1 && a.Known(false) && !a.Known(true), "channel: stable is read alone while Beta is off");
        var offers = new List<string?>();
        foreach (var beta in new[] { true, false, true, false, true })
        {
            if (!a.Known(beta)) await a.ReadAsync(beta);
            offers.Add(a.Offer(beta)?.Tag);
        }
        check(offers.SequenceEqual([Beta, Stable, Beta, Stable, Beta]) && web is { Api: 2, Pages: 0 }, "channel: five switches in a row show the right release each time, for one more call to GitHub");
        await a.ReadAsync(beta: true, again: true);
        check(web.Api == 4, "channel: Try again asks for both channels");
    }

    static async Task Pages(Action<bool, string> check)
    {
        // the hour's calls are used up before the switch to Beta
        var web = new GitHub();
        Releases.Http = web.Client();
        var a = new ApexChannels();
        await a.ReadAsync(beta: false, again: true);
        web.NoApi = true;
        await a.ReadAsync(beta: true);
        check(a.Offer(true) is { Tag: Beta, Assets: [{ Sha256.Length: 64, Name: "Apex-Radiance-5.0.0-beta.3-Manual-install.zip" }] } && a.BetaError is null,
              "channel: with GitHub's hourly limit reached the betas come from the public page, with their files and SHA-256");
        // the administrator window, opened after it: a start of its own
        var admin = new ApexChannels();
        await admin.ReadAsync(beta: true, again: true);
        check(admin.Offer(true)?.Tag == Beta && admin.Offer(false)?.Tag == Stable, "channel: the administrator window finds both channels without the API");
        // the notes GitHub gave for a beta are kept for such a day
        web.NoApi = false;
        await a.ReadAsync(beta: true, again: true);
        web.NoApi = true;
        await admin.ReadAsync(beta: true, again: true);
        check(admin.Offer(true)?.Body == "notes of " + Beta, "channel: a beta's notes are kept for a read without the API");
        // the same list for another mod: its test builds and its stable releases (an edition's build may be in an older one)
        check((await Releases.RecentAsync(Repo, experimental: false)).Select(r => r.Tag).SequenceEqual([Stable, "v4.3.17"]), "github: without the API the recent releases come from the public page");
    }

    static async Task Nothing(Action<bool, string> check)
    {
        var web = new GitHub { NoApi = true, NoPages = true };
        Releases.Http = web.Client();
        var a = new ApexChannels();
        string? said = null;
        try { await a.ReadAsync(beta: true, again: true); } catch (SetupException e) { said = e.Key; }
        check(said?.StartsWith("GitHub's download limit") == true && a.Offer(true) is null, "channel: neither the API nor the page: the limit is told");
        // stable answers, the betas do not: told, stable stays, and the next try clears it
        web.NoApi = web.NoPages = false;
        await a.ReadAsync(beta: false, again: true);
        web.NoApi = web.NoPages = true;
        await a.ReadAsync(beta: true);
        check(a.BetaError is SetupException && a.Offer(true)?.Tag == Stable && !a.Known(true), "channel: betas that cannot be read are told, not taken for \"no beta\"");
        check(!Releases.Newer(a.Offer(true)?.Version, "5.0.0-beta.2") && !Releases.LeavingBeta("5.0.0-beta.2", a.Offer(true)?.Version, true), "channel: an installed beta is not taken back by it");
        web.NoApi = web.NoPages = false;
        await a.ReadAsync(beta: true);
        check(a.BetaError is null && a.Offer(true)?.Tag == Beta, "channel: the next try finds them");
        // a later read that fails keeps the betas already known
        web.NoApi = web.NoPages = true;
        var threw = false;
        try { await a.ReadAsync(beta: true, again: true); } catch (SetupException) { threw = true; }
        web.NoApi = web.NoPages = false;
        await a.ReadAsync(beta: false, again: true);
        check(threw && a.Offer(true)?.Tag == Beta && a.BetaError is null, "channel: a failed read keeps the betas an earlier one gave");
        web.NoInternet = true;
        threw = false;
        try { await a.ReadAsync(beta: false, again: true); } catch (HttpRequestException) { threw = true; }
        check(threw && a.Offer(false) is null, "channel: without internet nothing is offered");
        // two reads at the same time: the one that fails last does not take back what the other found
        web.NoInternet = false;
        var gate = new TaskCompletionSource();
        var slow = new SlowThenFails(gate.Task, web.Client());
        Releases.Http = new HttpClient(slow);
        var b = new ApexChannels();
        var first = b.ReadAsync(beta: false, again: true);
        await b.ReadAsync(beta: true, again: true);
        gate.SetResult();
        threw = false;
        try { await first; } catch (HttpRequestException) { threw = true; }
        check(threw && b.Offer(true)?.Tag == Beta && b.Offer(false)?.Tag == Stable, "channel: an older read that fails late does not undo a newer one");
    }

    // the first two requests (the API, then the page) wait and fail, the rest go through
    sealed class SlowThenFails(Task gate, HttpClient next) : HttpMessageHandler
    {
        int _n;
        bool _failing;
        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage r, CancellationToken ct)
        {
            if (_n++ == 0 || _failing && r.RequestUri!.AbsolutePath.EndsWith("/releases/latest") && r.RequestUri.Host == "github.com")
            {
                await gate;
                _failing = true;
                return new(HttpStatusCode.NotFound) { RequestMessage = r };
            }
            return await next.SendAsync(new HttpRequestMessage(HttpMethod.Get, r.RequestUri), ct);
        }
    }

    // stable > beta > stable > beta on a made-up game, each installed by the engine from the made-up GitHub, whose API stops
    // answering half way: the mod and ts3wrap.exe always from the same release, the player's settings untouched
    static async Task Round(Action<bool, string> check, string top)
    {
        var zips = new Dictionary<string, byte[]>();
        byte[] Zip(string tag)
        {
            if (zips.TryGetValue(tag, out var done)) return done;
            using var m = new MemoryStream();
            using (var z = new ZipArchive(m, ZipArchiveMode.Create, true))
                foreach (var (name, body) in new[] { ("ApexRadiance.asi", "mod " + tag), ("ts3wrap.exe", "wrap " + tag), ("How to install.txt", "guide") })
                {
                    using var s = z.CreateEntry($"Apex Radiance {tag[1..]} - Manual install/{name}").Open();
                    s.Write(Encoding.ASCII.GetBytes(body));
                }
            return zips[tag] = m.ToArray();
        }
        var web = new GitHub { Download = Zip };
        Releases.Http = web.Client();
        var root = Path.Combine(top, "The Sims 3");
        var (bin, docs) = (Path.Combine(root, "Game", "Bin"), Path.Combine(top, "Documents", "The Sims 3"));
        Directory.CreateDirectory(bin);
        Directory.CreateDirectory(docs);
        var g = new Game(root, bin, "TS3W.exe", Edition.Steam, "1.67.2");
        var toml = Path.Combine(bin, "ApexRadiance.toml");
        const string mine = "[screen]\r\nfps_limit = 75\r\n";
        var a = new ApexChannels();
        await a.ReadAsync(beta: false, again: true);
        var wrong = new List<string>();
        foreach (var (beta, tag) in new[] { (false, Stable), (true, Beta), (false, Stable), (true, Beta), (false, Stable) })
        {
            web.NoApi = zips.Count == 2; // (from the third install on)
            if (!a.Known(beta)) await a.ReadAsync(beta);
            var shown = new Dictionary<string, Release?> { [Releases.Apex] = a.Offer(beta) };
            using (RestorePoints.Begin(bin, "Install {0}", "Apex Radiance"))
                await Engine.InstallAsync(g, [Components.Apex, Components.RestartHost], new GitHubSource { Shown = shown }, null, docs);
            if (!File.Exists(toml)) File.WriteAllText(toml, mine);
            string Of(string f) => File.Exists(Path.Combine(bin, f)) ? File.ReadAllText(Path.Combine(bin, f)) : "(none)";
            var m = Manifest.Load(bin);
            if (Of("ApexRadiance.asi") != "mod " + tag || Of("ts3wrap.exe") != "wrap " + tag || m.Versions[Components.RestartHost] != tag[1..]) wrong.Add($"{tag}: {Of("ApexRadiance.asi")}, {Of("ts3wrap.exe")}");
        }
        check(wrong.Count == 0, "channel round: stable, beta, stable, beta, stable, the mod and ts3wrap.exe always of the chosen release" + (wrong.Count > 0 ? ": " + string.Join("; ", wrong) : ""));
        check(File.ReadAllText(toml).Contains("fps_limit = 75"), "channel round: the player's settings are kept");
    }
}
