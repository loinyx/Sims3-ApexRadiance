using System.Numerics;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace ApexSetup;

// Test kits: a fix for one report, built by a kit-build workflow and published as a public prerelease kit-<report>-<rev>
// of the repo the report's issue is in (manifest.json, manifest.json.sig, kit.zip). The contract between the two sides is
// docs/features/launcher/test-kits.md. A kit changes nothing until the player presses Install; it is checked against the
// developers' keys, the files' hashes and the installed game, backed up file by file, and taken out again exactly.

// Part: which piece of Apex Radiance a file belongs to (null or "apex": always; "bridge", "restart-host": only where the
// game already has that piece, Kits.Applies), so a kit can carry every Apex file without adding a piece the player has not
public sealed record KitFile(string Path, string Target, string Sha256, long Size, string? Part = null);
public sealed record KitFix(string Repo, int? Pr, string? Sha);
public sealed record KitCheck(string File, string Pattern, int Min, string Meaning);
public sealed record KitPart(string Repo, string Sha, string? BaseRelease, string? Pr);

public sealed record KitManifest(int Schema, string KitId, int Report, string Title, DateTime Created, DateTime Expires,
    IReadOnlyList<string> Editions, KitPart? Apex, KitPart? Ours, IReadOnlyList<KitFile> Files, IReadOnlyList<KitFix> ContainsFixes,
    IReadOnlyList<KitCheck> Checks)
{
    // manifest.json as the workflow writes it; anything missing or of the wrong kind is a damaged kit
    public static KitManifest Parse(byte[] json)
    {
        try
        {
            var j = JsonNode.Parse(json) ?? throw new InvalidDataException("empty manifest");
            string S(JsonNode? n, string k) => n?[k]?.GetValue<string>() ?? throw new InvalidDataException("manifest: no " + k);
            string? O(JsonNode? n, string k) => n?[k]?.GetValue<string>();
            KitPart? Part(string k) => j[k] is JsonObject p ? new(S(p, "repo"), S(p, "sha"), O(p, "baseRelease"), O(p, "pr")) : null;
            DateTime When(string k) => DateTime.Parse(S(j, k), null, System.Globalization.DateTimeStyles.RoundtripKind).ToUniversalTime();
            var m = new KitManifest(
                j["schema"]?.GetValue<int>() ?? 0, S(j, "kitId"), j["report"]?.GetValue<int>() ?? 0, S(j, "title"), When("created"), When("expires"),
                (j["game"]?["editions"] as JsonArray ?? []).Select(e => e!.GetValue<string>()).ToList(),
                Part("apex"), Part("ours"),
                (j["files"] as JsonArray ?? []).Select(f => new KitFile(S(f, "path"), S(f, "target"), S(f, "sha256"), f!["size"]?.GetValue<long>() ?? -1, O(f, "part"))).ToList(),
                (j["containsFixes"] as JsonArray ?? []).Select(f => new KitFix(S(f, "repo"), f!["pr"]?.GetValue<int>(), O(f, "sha"))).ToList(),
                (j["confirm"]?["logChecks"] as JsonArray ?? []).Select(c => new KitCheck(S(c, "file"), S(c, "pattern"), c!["min"]?.GetValue<int>() ?? 1, O(c, "meaning") ?? "")).ToList());
            if (m.Schema != 1) throw new InvalidDataException("manifest: schema " + m.Schema);
            if (m.Files.Count == 0) throw new InvalidDataException("manifest: no files");
            return m;
        }
        catch (Exception e) when (e is JsonException or InvalidOperationException or FormatException) { throw new InvalidDataException("manifest: " + e.Message, e); }
    }
}

// The kit taken from a release: where its three files are
public sealed record KitRelease(string Repo, int Report, int Rev, string Tag, Asset Manifest, Asset Signature, Asset Zip);

// The kit in the game now as the launcher shows it (its answers and counters), in the launcher's data folder; what it changed
// is the game's own KitRecord
public sealed class KitBackup
{
    public string Dest { get; set; } = "";
    public bool Kept { get; set; }            // the file the kit replaced is in backup\<n>; false: there was none (the kit's file is deleted)
}

// what the kit changed in one game: kit.json in Game\Bin\Apex Radiance backup\kit, beside the backups and the staged files
public sealed class KitRecord
{
    public string KitId { get; set; } = "";
    public string Phase { get; set; } = "";   // installing, installed, removing
    public List<KitBackup> Files { get; set; } = [];
}

public sealed class KitState
{
    public string KitId { get; set; } = "";
    public string Repo { get; set; } = Releases.Modernization; // the repo of the report's issue (kits before 2.5.7: Sims 3 Modernization's)
    public int Report { get; set; }
    public string Bin { get; set; } = "";
    public string Dir { get; set; } = "";     // the kit's folder in the launcher's data: manifest.json, its signature, kit.zip
    public string Phase { get; set; } = "";   // installing, installed, removing
    public DateTime InstalledAt { get; set; }
    public bool HoldsApex { get; set; }
    public bool HoldsOurs { get; set; }
    public Dictionary<string, int> Counts { get; set; } = [];   // log check pattern -> matches over the sessions with the kit
    public int Sessions { get; set; }         // game sessions that ended with the kit in: from 1, Play asks whether it fixed the problem
    public string? Answer { get; set; }       // works, broken (the player's buttons)
    public string? Note { get; set; }
    public bool AnswerSent { get; set; }
    public bool CountersSent { get; set; }
    public bool Covered { get; set; }         // the released versions hold every fix: it comes out once the game is closed
}

public static partial class Kits
{
    // the repos whose releases carry kits, each for its own issues (issue numbers collide across them)
    public static readonly string[] Repos = [Releases.Apex, Releases.Modernization];

    // The developers' public keys (Ed25519, 32 bytes, base64). A new key ships in a launcher release before the old one goes.
    // Apex Radiance's (secret KIT_SIGNING_KEY of loinyx/Sims3-ApexRadiance, environment kits); Sims 3 Modernization's joins once it exists.
    // (launcher 2.5.17: the first key's seed never reached the secret and is gone, so it was replaced, not kept beside)
    public static readonly string[] Keys = ["lpx/4lsJGkSbz8vhV78E/N56KV/cXXqyx0GCkjt7dN4="];
    // Each repo's own keys: a kit signed for one repo's issue numbers is never taken for the other's (the numbers collide).
    public static IEnumerable<string> KeysOf(string repo) => repo == Releases.Apex ? Keys : [];

    public static string Root => Path.Combine(Paths.Data, "kits");
    static string StateFile => Path.Combine(Root, "active.json");

    [GeneratedRegex(@"^kit-(\d+)-(\d+)$")]
    private static partial Regex Tag();

    // ---------- reading the kits of the player's reports ----------

    // the newest rev of every kit for these reports, from the releases of each report's repo (all pages, drafts left out)
    public static async Task<List<KitRelease>> ListAsync(HttpClient http, IReadOnlyCollection<(string Repo, int Report)> reports, CancellationToken ct = default)
    {
        var found = new List<KitRelease>();
        foreach (var repo in reports.Select(r => r.Repo).Distinct())
        for (var page = 1; page <= 10; page++)
        {
            using var req = new HttpRequestMessage(HttpMethod.Get, $"https://api.github.com/repos/{repo}/releases?per_page=100&page={page}");
            req.Headers.UserAgent.ParseAdd("ApexLauncher");
            req.Headers.Accept.ParseAdd("application/vnd.github+json");
            using var r = await http.SendAsync(req, ct).ConfigureAwait(false);
            if (!r.IsSuccessStatusCode) throw new HttpRequestException($"releases: HTTP {(int)r.StatusCode}");
            if (JsonNode.Parse(await r.Content.ReadAsStringAsync(ct).ConfigureAwait(false)) is not JsonArray list) break;
            found.AddRange(Pick(list, repo, [.. reports.Where(r => r.Repo == repo).Select(r => r.Report)]));
            if (list.Count < 100) break;
        }
        return [.. found.GroupBy(k => (k.Repo, k.Report)).Select(g => g.MaxBy(k => k.Rev)!)];
    }

    // the kits of one page of a repo's releases: tag kit-<report>-<rev> of a wanted report, with its three files
    public static List<KitRelease> Pick(JsonArray releases, string repo, IReadOnlyCollection<int> reports)
    {
        var found = new List<KitRelease>();
        foreach (var r in releases)
            try
            {
                if (r?["draft"]?.GetValue<bool>() == true || Tag().Match(r?["tag_name"]?.GetValue<string>() ?? "") is not { Success: true } m) continue;
                if (!int.TryParse(m.Groups[1].Value, out var report) || !int.TryParse(m.Groups[2].Value, out var rev) || !reports.Contains(report)) continue;
                var assets = (r!["assets"] as JsonArray ?? []).Select(a => new Asset(a!["name"]!.GetValue<string>(), a["browser_download_url"]!.GetValue<string>(),
                    a["digest"]?.GetValue<string>() is { } d && d.StartsWith("sha256:") ? d[7..] : null, a["size"]?.GetValue<long>() ?? 0)).ToList();
                Asset? A(string name) => assets.FirstOrDefault(a => a.Name == name);
                if (A("manifest.json") is { } man && A("manifest.json.sig") is { } sig && A("kit.zip") is { } zip)
                    found.Add(new KitRelease(repo, report, rev, m.Value, man, sig, zip));
            }
            catch (Exception e) when (e is InvalidOperationException or NullReferenceException) { } // (a release of another shape: not a kit)
        return found;
    }

    // the player's issues in the kits' repos: the repo (as Repos spells it) and the issue number
    public static List<(string Repo, int Report)> ReportsOf(IEnumerable<SentReport> sent) =>
        [.. sent.SelectMany(r => Repos.Select(repo => (repo, m: Regex.Match(r.IssueUrl, $@"^https://github\.com/{Regex.Escape(repo)}/issues/(\d+)/?$", RegexOptions.IgnoreCase))))
            .Where(x => x.m.Success).Select(x => (x.repo, int.Parse(x.m.Groups[1].Value))).Distinct()];

    // ---------- checking a kit ----------

    public static string EditionId(Game g)
    {
        var v = g.Version.Split('.', ' ');
        var mm = v.Length >= 2 ? $"{v[0]}.{v[1]}" : g.Version;
        return $"{g.Edition.ToString().ToLowerInvariant()}-{mm}";
    }

    // Ed25519 (RFC 8032) over the exact bytes of manifest.json, against any of the keys
    public static bool Signed(byte[] manifest, string signatureBase64, IEnumerable<string>? keys = null)
    {
        byte[] sig;
        try { sig = Convert.FromBase64String(signatureBase64.Trim()); } catch (FormatException) { return false; }
        foreach (var k in keys ?? Keys)
            try { if (Ed25519.Verify(Convert.FromBase64String(k), manifest, sig)) return true; }
            catch (FormatException) { }
        return false;
    }

    // whether this game gets the file: the bridge's files only where Apex's RTX Remix bridge is in (its d3d9vk_x64.dll; NVIDIA's
    // own Remix has none), ts3wrap.exe only where the restart host is; an unknown part never
    public static bool Applies(KitFile f, Game g) => f.Part switch
    {
        null or "apex" => true,
        "bridge" => File.Exists(Path.Combine(g.Bin, ".trex", "d3d9vk_x64.dll")),
        "restart-host" => File.Exists(Path.Combine(g.Bin, "ts3wrap.exe")),
        _ => false,
    };

    // the folder a file goes to: Game\Bin or Mods\Packages; null for any other
    public static string? TargetDir(string target, Game g, string docs) => target switch { "bin" => g.Bin, "mods" => Scan.Packages(docs), _ => null };

    // a path inside its folder only: no drive, no root, no "..", nothing that resolves outside
    public static string? Inside(string dir, string rel)
    {
        if (rel.Length == 0 || Path.IsPathRooted(rel) || rel.Contains(':') || rel.Replace('\\', '/').Split('/').Any(s => s is "" or "." or "..")) return null;
        var root = Path.GetFullPath(dir).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        var full = Path.GetFullPath(Path.Combine(root, rel));
        return full.StartsWith(root, StringComparison.OrdinalIgnoreCase) ? full : null;
    }

    // why this kit may not go into this game (English, translated by the launcher), null when it may
    public static string? Problem(KitManifest m, Game g, State s, string docs, DateTime now)
    {
        if (m.Expires <= now) return "This test fix has expired.";
        if (m.Editions.Count > 0 && !m.Editions.Contains(EditionId(g), StringComparer.OrdinalIgnoreCase)) return "This test fix is for another version of The Sims 3.";
        if (m.Apex?.BaseRelease is { } b && s.ApexVersion != b) return "This test fix needs Apex Radiance {0}.";
        if (m.Files.Any(f => TargetDir(f.Target, g, docs) is not { } d || Inside(d, f.Path) is null)) return "This test fix holds a file in a place it may not change.";
        return null;
    }

    // ---------- download and the kit's folder ----------

    public static string DirOf(string repo, string kitId) => Path.Combine(Root, repo.Replace('/', '-'), kitId);

    // manifest.json and its signature into the kit's folder (small: read for every kit listed), checked and read
    public static async Task<KitManifest> PeekAsync(KitRelease k, CancellationToken ct = default)
    {
        var dir = DirOf(k.Repo, k.Tag);
        foreach (var a in new[] { k.Manifest, k.Signature })
            if (!File.Exists(Path.Combine(dir, a.Name))) await Releases.DownloadAsync(a, dir, ct);
        try
        {
            var bytes = await File.ReadAllBytesAsync(Path.Combine(dir, "manifest.json"), ct);
            if (!Signed(bytes, await File.ReadAllTextAsync(Path.Combine(dir, "manifest.json.sig"), ct), KeysOf(k.Repo))) throw new KitException("This test fix is not signed by the developers.");
            var m = KitManifest.Parse(bytes);
            if (m.KitId != k.Tag || m.Report != k.Report) throw new KitException("This test fix is not signed by the developers.");
            return m;
        }
        catch (Exception) // (a download cut short is not kept: read again next time)
        {
            foreach (var a in new[] { k.Manifest, k.Signature })
                try { File.Delete(Path.Combine(dir, a.Name)); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
            throw;
        }
    }

    // kit.zip, when the player presses Install (a fresh copy each time: a damaged one is never kept)
    public static async Task FetchAsync(KitRelease k, CancellationToken ct = default)
    {
        var dir = DirOf(k.Repo, k.Tag);
        if (Directory.Exists(Path.Combine(dir, "files"))) Directory.Delete(Path.Combine(dir, "files"), true);
        await Releases.DownloadAsync(k.Zip, dir, ct);
    }

    // a kit's folder as it must be: signed, kit.zip unpacked into files\, each file with the manifest's size and hash. Checked again
    // by whoever installs it (the administrator copy too).
    public static KitManifest Open(string dir, IEnumerable<string>? keys = null)
    {
        var bytes = File.ReadAllBytes(Path.Combine(dir, "manifest.json"));
        if (!Signed(bytes, File.ReadAllText(Path.Combine(dir, "manifest.json.sig")), keys)) throw new KitException("This test fix is not signed by the developers.");
        var m = KitManifest.Parse(bytes);
        var files = Path.Combine(dir, "files");
        if (!Directory.Exists(files))
        {
            var zip = Path.Combine(dir, "kit.zip");
            using (var z = System.IO.Compression.ZipFile.OpenRead(zip))
                foreach (var e in z.Entries)
                    if (e.Name.Length > 0 && Inside(files, e.FullName) is null) throw new KitException("This test fix holds a file in a place it may not change.");
            System.IO.Compression.ZipFile.ExtractToDirectory(zip, files);
        }
        foreach (var f in m.Files)
        {
            var src = Inside(files, f.Path);
            if (src is null || !File.Exists(src) || f.Size >= 0 && new FileInfo(src).Length != f.Size || !Verify.Sha256Of(src).Equals(f.Sha256, StringComparison.OrdinalIgnoreCase))
                throw new KitException("The download of the test fix is damaged. Try again.");
        }
        return m;
    }

    // ---------- install and removal ----------

    public static KitState? Active()
    {
        try { return File.Exists(StateFile) ? JsonSerializer.Deserialize(File.ReadAllText(StateFile), SetupJson.Default.KitState) : null; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { Engine.Log(e); return null; }
    }

    public static void Store(KitState s)
    {
        Directory.CreateDirectory(Root);
        Fs.WriteAtomic(StateFile, JsonSerializer.Serialize(s, SetupJson.Default.KitState));
    }

    // The record of the kit in one game, its staged files and its backups live in that game's own backup folder
    // (Game\Bin\Apex Radiance backup\kit), as protected as Game\Bin: the administrator copy never acts on files the
    // player's account could have changed after they were checked.
    public static string RecordDir(string bin) => Path.Combine(Manifest.DirOf(bin), "kit");

    public static KitRecord? LoadRecord(string bin)
    {
        var f = Path.Combine(RecordDir(bin), "kit.json");
        try { return File.Exists(f) ? JsonSerializer.Deserialize(File.ReadAllText(f), SetupJson.Default.KitRecord) : null; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { Engine.Log(e); return null; }
    }

    static void StoreRecord(string bin, KitRecord r) => Fs.WriteAtomic(Path.Combine(RecordDir(bin), "kit.json"), JsonSerializer.Serialize(r, SetupJson.Default.KitRecord));

    // a folder on the way to a Mods file that is a link elsewhere (a junction to Windows, say): refused for the administrator copy
    static bool Linked(string docs, string dest)
    {
        var top = Path.GetFullPath(docs).TrimEnd(Path.DirectorySeparatorChar);
        for (var d = Path.GetDirectoryName(dest); d is not null && d.StartsWith(top, StringComparison.OrdinalIgnoreCase); d = Path.GetDirectoryName(d))
            if (Directory.Exists(d) && new DirectoryInfo(d).Attributes.HasFlag(FileAttributes.ReparsePoint)) return true;
        return false;
    }

    // where each of the kit's files goes in this game, refused when one would leave its folder
    // (a mod the player already has elsewhere in Packages is replaced where it is, and backed up: never loaded twice)
    static List<string> Dests(KitManifest m, Game g, string docs)
    {
        var have = Mods.Files(Scan.Packages(docs), "*.package").Where(p => !ModMerge.Keeps(docs, p)).Order(StringComparer.OrdinalIgnoreCase)
            .GroupBy(p => Path.GetFileName(p), StringComparer.OrdinalIgnoreCase).ToDictionary(x => x.Key, x => x.First(), StringComparer.OrdinalIgnoreCase);
        string At(KitFile f, string d) => f.Target == "mods" && !File.Exists(d) && have.TryGetValue(Path.GetFileName(d), out var at) ? at : d;
        return [.. m.Files.Select(f => TargetDir(f.Target, g, docs) is { } root && Inside(root, f.Path) is { } d && At(f, d) is var to
            && !(f.Target == "mods" && Elevation.IsElevated && Linked(docs, to)) ? to : throw new KitException("This test fix holds a file in a place it may not change."))];
    }

    // Checks the kit again, stages its files in the game's backup folder and checks those copies (what goes in is what was
    // checked), backs up every file it replaces and writes the record before the first copy; a failure puts everything back.
    // A kit already in a game comes out first: one at a time.
    public static KitState Install(string repo, string dir, Game g, State s, string docs, DateTime now, IEnumerable<string>? keys = null)
    {
        if (Games.IsRunning()) throw new KitException("Close the game first");
        keys ??= KeysOf(repo);
        Open(dir, keys);
        var bytes = File.ReadAllBytes(Path.Combine(dir, "manifest.json"));
        var sig = File.ReadAllText(Path.Combine(dir, "manifest.json.sig"));
        if (!Signed(bytes, sig, keys)) throw new KitException("This test fix is not signed by the developers.");
        var m = KitManifest.Parse(bytes);
        if (Problem(m, g, s, docs, now) is { } why) throw new KitException(why, m.Apex?.BaseRelease ?? "");
        m = m with { Files = [.. m.Files.Where(f => Applies(f, g))] }; // (every file was checked above; only this game's go in)
        if (m.Files.Count == 0) throw new KitException("This test fix changes nothing in this game.");
        var dests = Dests(m, g, docs);
        if (Active() is { } old && !string.Equals(old.Bin, g.Bin, StringComparison.OrdinalIgnoreCase)) Remove(old.Bin, Scan.DocumentsFor(Games.FromFolder(old.Bin) ?? g));
        Remove(g.Bin, docs);

        var rec = RecordDir(g.Bin);
        Directory.CreateDirectory(Path.Combine(rec, "files"));
        Directory.CreateDirectory(Path.Combine(rec, "backup"));
        File.WriteAllBytes(Path.Combine(rec, "manifest.json"), bytes);
        File.WriteAllText(Path.Combine(rec, "manifest.json.sig"), sig);
        for (var i = 0; i < m.Files.Count; i++)
        {
            var staged = Path.Combine(rec, "files", i.ToString());
            File.Copy(Inside(Path.Combine(dir, "files"), m.Files[i].Path)!, staged, true);
            if (m.Files[i].Size >= 0 && new FileInfo(staged).Length != m.Files[i].Size || !Verify.Sha256Of(staged).Equals(m.Files[i].Sha256, StringComparison.OrdinalIgnoreCase))
            {
                Directory.Delete(rec, true);
                throw new KitException("The download of the test fix is damaged. Try again.");
            }
        }
        var record = new KitRecord { KitId = m.KitId, Phase = "installing" };
        for (var i = 0; i < m.Files.Count; i++)
        {
            var keep = File.Exists(dests[i]);
            if (keep) File.Copy(dests[i], Path.Combine(rec, "backup", i.ToString()), true);
            record.Files.Add(new KitBackup { Dest = dests[i], Kept = keep });
        }
        StoreRecord(g.Bin, record);
        var st = new KitState { KitId = m.KitId, Repo = repo, Report = m.Report, Bin = g.Bin, Dir = dir, Phase = "installing", InstalledAt = now, HoldsApex = m.Apex is not null, HoldsOurs = m.Ours is not null };
        Store(st);
        var done = 0;
        try
        {
            for (; done < dests.Count; done++)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(dests[done])!);
                File.Copy(Path.Combine(rec, "files", done.ToString()), dests[done], true);
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            record.Files = record.Files.Take(done + 1).ToList(); // (the one that failed too: a copy cut short may have changed it)
            StoreRecord(g.Bin, record);
            // (a file still in use stays on the record: the next start, or Remove, finishes putting it back)
            try { Remove(g.Bin, docs); } catch (KitException k) { Engine.Log(k); }
            throw new KitException("The test fix could not be copied into the game. Nothing was changed.", e.Message);
        }
        record.Phase = st.Phase = "installed";
        StoreRecord(g.Bin, record);
        Engine.Log(new InvalidOperationException($"kit {m.KitId} installed: {string.Join("; ", record.Files.Select(b => (b.Kept ? "replaced " : "added ") + b.Dest))}"));
        Store(st);
        return st;
    }

    // Every file of the game's kit record back as it was before the kit, then the record, the backups and the launcher's own
    // note of it go. Only files inside this game's Game\Bin and Mods\Packages are touched, from the backups beside the record.
    // Also finishes an install or removal cut short; a file whose folder is gone counts as done.
    public static void Remove(string bin, string docs)
    {
        if (LoadRecord(bin) is { } record)
        {
            var rec = RecordDir(bin);
            var packages = Scan.Packages(docs);
            bool In(string root, string d) => Inside(root, Path.GetRelativePath(root, d)) is { } x && x.Equals(Path.GetFullPath(d), StringComparison.OrdinalIgnoreCase);
            bool Ours(string d) => In(bin, d) || In(packages, d) && !(Elevation.IsElevated && Linked(docs, d));
            var cut = record.Phase == "installing"; // (an install cut short: a copy at a place may be half written, and is the kit's)
            record.Phase = "removing";
            StoreRecord(bin, record);
            var failed = false;
            var said = new List<string>();
            for (var i = 0; i < record.Files.Count; i++)
            {
                var b = record.Files[i];
                var (keep, staged) = (Path.Combine(rec, "backup", i.ToString()), Path.Combine(rec, "files", i.ToString()));
                try
                {
                    // a place gone (a folder renamed, another Documents) or holding another version the player put there since
                    // is left as it is, and the player's original before the kit goes to Backups instead of being lost
                    var gone = !Ours(b.Dest) || !Directory.Exists(Path.GetDirectoryName(b.Dest));
                    var changed = !gone && !cut && File.Exists(b.Dest) && File.Exists(staged) && !Mods.Same(staged, b.Dest) && !(b.Kept && File.Exists(keep) && Mods.Same(keep, b.Dest));
                    if (gone || changed)
                    {
                        var aside = b.Kept && File.Exists(keep) ? Mods.Free(Path.Combine(Backups.Of(docs, "Kit leftovers"), Path.GetFileName(b.Dest))) : null;
                        if (aside is not null) { Directory.CreateDirectory(Path.GetDirectoryName(aside)!); File.Copy(keep, aside); }
                        said.Add($"left {b.Dest} ({(gone ? "its place is gone" : "changed since")}){(aside is null ? "" : ", original kept in " + aside)}");
                    }
                    else if (b.Kept && File.Exists(keep)) { File.Copy(keep, b.Dest, true); said.Add("restored " + b.Dest); }
                    else if (!b.Kept && File.Exists(b.Dest)) { File.Delete(b.Dest); said.Add("deleted " + b.Dest); }
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); failed = true; }
            }
            Engine.Log(new InvalidOperationException($"kit {record.KitId} taken out: {string.Join("; ", said)}"));
            // (the record stays: the next start, or the next try, finishes it)
            if (failed) throw new KitException("The test fix could not be taken out completely. Close the game and try again.");
            Directory.Delete(rec, true);
        }
        if (Active() is { } st && string.Equals(st.Bin, bin, StringComparison.OrdinalIgnoreCase))
        {
            var mine = Path.GetFullPath(st.Dir).StartsWith(Path.GetFullPath(Root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
            try { if (mine && Directory.Exists(st.Dir)) Directory.Delete(st.Dir, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
            File.Delete(StateFile);
        }
    }

    // ---------- after a session: the log checks ----------

    // the files a log check names, where Apex Radiance and Sims 3 Modernization write them
    static IEnumerable<string> LogsNamed(string name, string bin, string docs) =>
        new[] { Scan.ApexDir(docs), bin, Path.Combine(bin, "Apex Radiance"), docs }.Select(d => Path.Combine(d, name)).Where(File.Exists).Distinct(StringComparer.OrdinalIgnoreCase);

    // Adds the matches of each check in the logs the session wrote (changed since it started). No log content leaves the PC.
    // shortcut: a log that keeps growing across sessions is counted whole again each time; fine while checks ask for a few matches.
    public static void Count(KitState st, KitManifest m, string docs, DateTime sessionStart)
    {
        foreach (var c in m.Checks)
        {
            var n = 0;
            foreach (var f in LogsNamed(c.File, st.Bin, docs).Where(f => File.GetLastWriteTimeUtc(f) >= sessionStart.ToUniversalTime()))
                try { n += Regex.Matches(File.ReadAllText(f), c.Pattern, RegexOptions.None, TimeSpan.FromSeconds(2)).Count; }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException or RegexMatchTimeoutException) { Engine.Log(e); }
            st.Counts[c.Pattern] = st.Counts.GetValueOrDefault(c.Pattern) + n;
        }
    }

    public static bool Confirmed(KitState st, KitManifest m) => m.Checks.Count > 0 && m.Checks.All(c => st.Counts.GetValueOrDefault(c.Pattern) >= c.Min);

    public static int Runs(KitState st) => st.Counts.Count == 0 ? 0 : st.Counts.Values.Min();

    // ---------- the fix in a release ----------

    // Whether the latest releases hold every fix the kit carries: a pull request merged into the release's history, or a commit
    // that is an ancestor of the release's tag (GitHub's compare across the fork network). Unknown repos never count.
    public static async Task<bool> Released(HttpClient http, KitManifest m, string? apexTag, string? oursTag, CancellationToken ct = default)
    {
        if (m.ContainsFixes.Count == 0) return false;
        foreach (var f in m.ContainsFixes)
        {
            var tag = f.Repo.Equals(Releases.Apex, StringComparison.OrdinalIgnoreCase) ? apexTag : f.Repo.Equals(Releases.Modernization, StringComparison.OrdinalIgnoreCase) ? oursTag : null;
            if (tag is null) return false;
            var sha = f.Sha;
            if (f.Pr is { } pr)
            {
                var p = await Get(http, $"https://api.github.com/repos/{f.Repo}/pulls/{pr}", ct);
                if (p?["merged_at"] is null) return false; // (JSON null reads as no node)
                sha = p["merge_commit_sha"]?.GetValue<string>();
            }
            if (sha is null) return false;
            var c = await Get(http, $"https://api.github.com/repos/{f.Repo}/compare/{Uri.EscapeDataString(tag)}...{sha}", ct);
            if (c?["status"]?.GetValue<string>() is not ("behind" or "identical")) return false;
        }
        return true;
    }

    static async Task<JsonNode?> Get(HttpClient http, string url, CancellationToken ct)
    {
        using var req = new HttpRequestMessage(HttpMethod.Get, url);
        req.Headers.UserAgent.ParseAdd("ApexLauncher");
        req.Headers.Accept.ParseAdd("application/vnd.github+json");
        using var r = await http.SendAsync(req, ct).ConfigureAwait(false);
        return r.IsSuccessStatusCode ? JsonNode.Parse(await r.Content.ReadAsStringAsync(ct).ConfigureAwait(false)) : null;
    }

    // what the relay posts on the report's issue: the player's answer or the counters, never log content
    public static JsonObject Feedback(KitState st, KitManifest m, string source, string answer, string edition, string? apexVersion) => new()
    {
        ["kitId"] = st.KitId, ["repo"] = st.Repo, ["source"] = source, ["answer"] = answer, ["note"] = st.Note ?? "",
        ["logChecks"] = new JsonArray([.. m.Checks.Select(c => (JsonNode)new JsonObject { ["pattern"] = c.Pattern, ["count"] = st.Counts.GetValueOrDefault(c.Pattern) })]),
        ["gameEdition"] = edition, ["apexVersion"] = apexVersion ?? "",
    };
}

// a refusal the player reads (English, translated with its argument)
public sealed class KitException(string message, string arg = "") : Exception(message)
{
    public string Arg { get; } = arg;
}

// RFC 8032 Ed25519 verification (no signing), over System.Numerics.BigInteger: one manifest a time, so speed does not matter
public static class Ed25519
{
    static readonly BigInteger P = BigInteger.Pow(2, 255) - 19;
    static readonly BigInteger L = BigInteger.Pow(2, 252) + BigInteger.Parse("27742317777372353535851937790883648493");
    static readonly BigInteger D = M(-121665 * Inv(121666));
    static readonly BigInteger I = BigInteger.ModPow(2, (P - 1) / 4, P);
    static readonly (BigInteger X, BigInteger Y, BigInteger Z, BigInteger T) B = Base();

    static BigInteger M(BigInteger x) => (x % P + P) % P;
    static BigInteger Inv(BigInteger x) => BigInteger.ModPow(M(x), P - 2, P);
    static BigInteger Le(ReadOnlySpan<byte> b) => new(b, isUnsigned: true, isBigEndian: false);

    static (BigInteger, BigInteger, BigInteger, BigInteger) Base()
    {
        var y = M(4 * Inv(5));
        return (Recover(y, 0)!.Value, y, 1, M(Recover(y, 0)!.Value * y));
    }

    static BigInteger? Recover(BigInteger y, int sign)
    {
        if (y >= P) return null;
        var x2 = M((y * y - 1) * Inv(D * y * y + 1));
        if (x2 == 0) return sign == 0 ? 0 : null;
        var x = BigInteger.ModPow(x2, (P + 3) / 8, P);
        if (M(x * x - x2) != 0) x = M(x * I);
        if (M(x * x - x2) != 0) return null;
        if ((int)(x & 1) != sign) x = P - x;
        return x;
    }

    static (BigInteger, BigInteger, BigInteger, BigInteger)? Decode(ReadOnlySpan<byte> b)
    {
        if (b.Length != 32) return null;
        var y = Le(b);
        var sign = (int)(y >> 255) & 1;
        y &= (BigInteger.One << 255) - 1;
        return Recover(y, sign) is { } x ? (x, y, 1, M(x * y)) : null;
    }

    static (BigInteger X, BigInteger Y, BigInteger Z, BigInteger T) Add((BigInteger X, BigInteger Y, BigInteger Z, BigInteger T) p, (BigInteger X, BigInteger Y, BigInteger Z, BigInteger T) q)
    {
        var a = M((p.Y - p.X) * (q.Y - q.X));
        var b = M((p.Y + p.X) * (q.Y + q.X));
        var c = M(2 * p.T * q.T * D);
        var d = M(2 * p.Z * q.Z);
        var (e, f, g, h) = (M(b - a), M(d - c), M(d + c), M(b + a));
        return (M(e * f), M(g * h), M(f * g), M(e * h));
    }

    static (BigInteger X, BigInteger Y, BigInteger Z, BigInteger T) Mul(BigInteger s, (BigInteger X, BigInteger Y, BigInteger Z, BigInteger T) p)
    {
        (BigInteger, BigInteger, BigInteger, BigInteger) r = (0, 1, 1, 0);
        while (s > 0)
        {
            if (!s.IsEven) r = Add(r, p);
            p = Add(p, p);
            s >>= 1;
        }
        return r;
    }

    static byte[] Encode((BigInteger X, BigInteger Y, BigInteger Z, BigInteger T) p)
    {
        var z = Inv(p.Z);
        var (x, y) = (M(p.X * z), M(p.Y * z));
        var b = new byte[32];
        y.TryWriteBytes(b, out _, isUnsigned: true, isBigEndian: false);
        b[31] |= (byte)((int)(x & 1) << 7);
        return b;
    }

    // (signing: for the tests and the developers' own tools; the launcher only verifies)
    public static (byte[] PublicKey, byte[] Signature) Sign(byte[] seed, byte[] message)
    {
        var h = SHA512.HashData(seed);
        h[0] &= 248; h[31] &= 127; h[31] |= 64;
        var a = Le(h.AsSpan(0, 32));
        var pk = Encode(Mul(a, B));
        var r = Le(SHA512.HashData([.. h.AsSpan(32), .. message])) % L;
        var big = Encode(Mul(r, B));
        var k = Le(SHA512.HashData([.. big, .. pk, .. message])) % L;
        var s = new byte[32];
        ((r + k * a) % L).TryWriteBytes(s, out _, isUnsigned: true, isBigEndian: false);
        return (pk, [.. big, .. s]);
    }

    public static bool Verify(byte[] publicKey, byte[] message, byte[] signature)
    {
        if (publicKey.Length != 32 || signature.Length != 64) return false;
        if (Decode(publicKey) is not { } a || Decode(signature.AsSpan(0, 32)) is not { } r) return false;
        var s = Le(signature.AsSpan(32));
        if (s >= L) return false;
        var k = Le(SHA512.HashData([.. signature.AsSpan(0, 32), .. publicKey, .. message])) % L;
        var left = Mul(s, B);
        var right = Add(r, Mul(k, a));
        return M(left.X * right.Z - right.X * left.Z) == 0 && M(left.Y * right.Z - right.Y * left.Z) == 0;
    }
}
