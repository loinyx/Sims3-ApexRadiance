using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace ApexSetup;

// What Send logs adds around the relay: the captures the game's Report a problem page saved, the reports this PC sent and their
// state, read from each report's public GitHub issue (no sign-in, the relay unchanged).

// One folder of Documents\...\The Sims 3\Apex Radiance\Captures (features/captures.cpp: "YYYY-MM-DD HH-MM-SS <kind>").
// Size: on disk; Packed: what it adds to a report's zip (SendLogs.Packed), which the 24 MB limit counts
public sealed record GameCapture(string Dir, string Title, string Kind, DateTime When, long Size, string? Shot, long Packed = 0);

public static partial class GameCaptures
{
    [GeneratedRegex(@"^(\d{4}-\d{2}-\d{2}) (\d{2})-(\d{2})-(\d{2}) (.+?)(?: \(\d+\))?$")]
    private static partial Regex Name();

    public static string Root(string docs) => Path.Combine(Scan.ApexDir(docs), "Captures");

    // newest first; a folder that can't be read is left out
    public static List<GameCapture> List(string docs)
    {
        var root = Root(docs);
        if (!Directory.Exists(root)) return [];
        var found = new List<GameCapture>();
        IEnumerable<string> dirs;
        try { dirs = Directory.EnumerateDirectories(root).ToList(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); return []; }
        foreach (var dir in dirs)
            try
            {
                var name = Path.GetFileName(dir);
                var m = Name().Match(name);
                var when = m.Success && DateTime.TryParse($"{m.Groups[1].Value} {m.Groups[2].Value}:{m.Groups[3].Value}:{m.Groups[4].Value}", System.Globalization.CultureInfo.InvariantCulture, System.Globalization.DateTimeStyles.None, out var w)
                    ? w : Directory.GetCreationTime(dir);
                var files = new DirectoryInfo(dir).EnumerateFiles("*", SearchOption.AllDirectories).ToList();
                var notes = Path.Combine(dir, "User notes.txt");
                var title = File.Exists(notes) ? File.ReadLines(notes).FirstOrDefault(l => l.StartsWith("Title:", StringComparison.Ordinal))?[6..].Trim() ?? "" : "";
                var shot = files.Where(f => f.Name.Equals("Screenshot.png", StringComparison.OrdinalIgnoreCase)).OrderBy(f => f.FullName.Length).FirstOrDefault()?.FullName;
                found.Add(new(dir, title, m.Success ? m.Groups[5].Value : name, when, files.Sum(f => f.Length), shot, files.Sum(f => SendLogs.Packed(f.Name, f.Length))));
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        return [.. found.OrderByDescending(c => c.When)];
    }
}

// A report this PC sent. State: sent, seen, answered, fixed, notplanned, duplicate.
public sealed class SentReport
{
    public string Id { get; set; } = "";
    public string Title { get; set; } = "";
    public string Target { get; set; } = "apex";
    public DateTime Sent { get; set; }
    public string IssueUrl { get; set; } = "";
    public string State { get; set; } = "sent";
    public string? ReplyBy { get; set; }
    public string? Reply { get; set; }
    public DateTime? ReplyAt { get; set; }
    public DateTime? SeenAt { get; set; }    // the first label or assignee a developer gave the issue
    public DateTime? ClosedAt { get; set; }
    public int Captures { get; set; }
    public int Logs { get; set; }
    public bool Unread { get; set; }      // the state changed since the player last looked
    public List<string> Labels { get; set; } = [];   // the issue's labels (fix-in-kit, fix-in-experimental, fixed: Kits' notices)
    public string? Milestone { get; set; }           // the issue's milestone, vX.Y.Z: the release the fix ships in
    public DateTime Checked { get; set; }
}

public static class SentReports
{
    public static string FilePath => Path.Combine(Paths.Data, "reports.json");
    public static readonly string[] Finished = ["fixed", "notplanned", "duplicate"];

    public static List<SentReport> Load()
    {
        try { return File.Exists(FilePath) ? JsonSerializer.Deserialize(File.ReadAllText(FilePath), SetupJson.Default.ListSentReport) ?? [] : []; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return []; }
    }

    public static void Store(List<SentReport> all)
    {
        Directory.CreateDirectory(Paths.Data);
        Fs.WriteAtomic(FilePath, JsonSerializer.Serialize(all, SetupJson.Default.ListSentReport));
    }

    public static void Add(SentReport r)
    {
        lock (Gate)
        {
            var all = Load();
            all.RemoveAll(x => x.Id == r.Id);
            all.Insert(0, r);
            Store(all);
        }
    }
    static readonly object Gate = new();

    // https://github.com/<owner>/<repo>/issues/<n> -> the API address of that issue
    public static string? ApiOf(string issueUrl) =>
        Regex.Match(issueUrl, @"^https://github\.com/([\w.-]+)/([\w.-]+)/issues/(\d+)/?$") is { Success: true } m
            ? $"https://api.github.com/repos/{m.Groups[1].Value}/{m.Groups[2].Value}/issues/{m.Groups[3].Value}" : null;

    // The state an issue and its comments say. The issue's own author (the relay's account) does not count as an answer;
    // the "seen" label or an assignee means a developer has seen it (the relay adds "send-logs" and "unsure" itself, and
    // other labels say nothing about who looked).
    public static (string State, string? By, string? Reply, DateTime? At) Read(JsonNode issue, JsonArray comments)
    {
        string S(JsonNode? n, string k) { try { return n?[k]?.GetValue<string>() ?? ""; } catch (InvalidOperationException) { return ""; } }
        if (S(issue, "state") == "closed")
            return (S(issue, "state_reason") switch { "not_planned" => "notplanned", "duplicate" => "duplicate", _ => "fixed" }, null, null, When(S(issue, "closed_at")));
        var author = S(issue["user"], "login");
        var dev = comments.LastOrDefault(c => S(c, "author_association") is "OWNER" or "MEMBER" or "COLLABORATOR" && S(c?["user"], "login") != author);
        if (dev is not null)
            return ("answered", S(dev["user"], "login"), Plain(S(dev, "body")), When(S(dev, "created_at")));
        var seen = (issue["labels"] as JsonArray ?? []).Any(l => S(l, "name").Equals(SeenLabel, StringComparison.OrdinalIgnoreCase));
        var assigned = (issue["assignees"] as JsonArray)?.Count > 0;
        return (seen || assigned ? "seen" : "sent", null, null, null);
    }

    static DateTime? When(string s) => DateTime.TryParse(s, null, System.Globalization.DateTimeStyles.RoundtripKind, out var at) ? at.ToUniversalTime() : null;

    // the label a developer adds by hand once they have looked at a report
    public const string SeenLabel = "seen";

    // the labels the launcher tells the player about (docs/features/launcher/test-kits.md, Notices)
    public static readonly string[] Notices = ["fix-in-kit", "fix-in-experimental"];

    // when a developer first added the "seen" label or took the issue, from its events
    public static DateTime? SeenOf(JsonArray events)
    {
        foreach (var e in events)
            try
            {
                var kind = e?["event"]?.GetValue<string>();
                var seen = kind == "assigned" || kind == "labeled" && (e?["label"]?["name"]?.GetValue<string>() ?? "").Equals(SeenLabel, StringComparison.OrdinalIgnoreCase);
                if (seen && When(e?["created_at"]?.GetValue<string>() ?? "") is { } at) return at;
            }
            catch (InvalidOperationException) { }
        return null;
    }

    // a reply's first words as plain text: no quotes, code, links or markup
    public static string Plain(string md)
    {
        var lines = md.Replace("\r", "").Split('\n').Where(l => !l.TrimStart().StartsWith('>') && !l.TrimStart().StartsWith("```"));
        var s = Regex.Replace(string.Join(' ', lines), @"!?\[([^\]]*)\]\([^)]*\)", "$1");
        s = Regex.Replace(s, @"[*_`#]+", "");
        s = Regex.Replace(s, @"\s+", " ").Trim();
        return s.Length > 240 ? s[..240].TrimEnd() + "…" : s;
    }

    // reads every unfinished report's issue; marks Unread when its state changed. Returns true when something changed.
    public static async Task<bool> Refresh(HttpClient http, CancellationToken ct = default)
    {
        var all = Load();
        var changed = false;
        foreach (var r in all.Where(r => !Finished.Contains(r.State)))
        {
            if (ApiOf(r.IssueUrl) is not { } api) continue;
            try
            {
                var issue = await Get(http, api, ct);
                var comments = (issue?["comments"]?.GetValue<int>() ?? 0) > 0 ? await Get(http, api + "/comments?per_page=100", ct) as JsonArray ?? [] : [];
                if (issue is null) continue;
                var (state, by, reply, at) = Read(issue, comments);
                r.Checked = DateTime.UtcNow;
                // (when it was seen: the issue's first label or assignee, read once)
                if (r.SeenAt is null && state != "sent" && await Get(http, api + "/events?per_page=100", ct) is JsonArray events) r.SeenAt = SeenOf(events);
                // (a notice label that comes, or a milestone, is news too)
                var labels = (issue["labels"] as JsonArray ?? []).Select(l => { try { return l?["name"]?.GetValue<string>() ?? ""; } catch (InvalidOperationException) { return ""; } }).Where(l => l.Length > 0).ToList();
                var milestone = issue["milestone"]?["title"]?.GetValue<string>();
                if (!labels.SequenceEqual(r.Labels) || milestone != r.Milestone)
                {
                    if (labels.Except(r.Labels).Any(Notices.Contains) || milestone is not null && milestone != r.Milestone) r.Unread = true;
                    (r.Labels, r.Milestone, changed) = (labels, milestone, true);
                }
                if (state == r.State && reply == r.Reply) continue;
                if (Finished.Contains(state)) (r.ClosedAt, at) = (at, null);
                (r.State, r.ReplyBy, r.Reply, r.ReplyAt, r.Unread) = (state, by ?? r.ReplyBy, reply ?? r.Reply, at ?? r.ReplyAt, true);
                changed = true;
            }
            catch (Exception e) when (e is HttpRequestException or TaskCanceledException or JsonException or InvalidOperationException) { }
        }
        // (into the file as it is now: a report sent while the issues were read stays)
        if (changed || all.Count > 0)
            lock (Gate)
            {
                var now = Load();
                foreach (var r in all) if (now.FindIndex(x => x.Id == r.Id) is var i and >= 0) now[i] = r;
                Store(now);
            }
        return changed;
    }

    static async Task<JsonNode?> Get(HttpClient http, string url, CancellationToken ct)
    {
        using var req = new HttpRequestMessage(HttpMethod.Get, url);
        req.Headers.UserAgent.ParseAdd("ApexLauncher");
        req.Headers.Accept.ParseAdd("application/vnd.github+json");
        using var r = await http.SendAsync(req, ct).ConfigureAwait(false);
        if (!r.IsSuccessStatusCode) return null; // (403/429: GitHub's hourly limit; tried again later)
        return JsonNode.Parse(await r.Content.ReadAsStringAsync(ct).ConfigureAwait(false));
    }
}
