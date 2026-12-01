using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace ApexSetup;

// A report can carry the player's last benchmark result (the "bench-v1" JSON a Modernization tool wrote, see ModernizationTools):
// the file goes into the report zip and its summary goes to the relay as the optional "bench" of the create request.
public static class ReportBench
{
    // what the player says the problem is: only Performance changes anything (the benchmark is offered and attached by default)
    public enum ProblemKind { NotSure, Crash, Performance, Looks }

    public static bool IsPerformance(ProblemKind k) => k == ProblemKind.Performance;

    // attach the last benchmark by default only for a performance report that has one
    public static bool AttachByDefault(ProblemKind k, bool haveResult) => haveResult && IsPerformance(k);

    // "Run benchmark first": a performance report, and the Modernization tools offer a benchmark
    public static bool OfferRun(ProblemKind k, bool toolOffered) => toolOffered && IsPerformance(k);

    // the benchmark tool of the Modernization section, if it has one
    public static ModernizationTools.Tool? BenchTool(IEnumerable<ModernizationTools.Source> sources) =>
        sources.FirstOrDefault(s => s.Id == "modernization")?.Tools.FirstOrDefault(t => t.ResultKind == ModernizationTools.BenchKind);

    public sealed record Last(string Path, DateTime Started, double FpsAvg);

    // the stored result, when its file is still there and is a passed bench-v1 with an arm; otherwise null
    public static Last? Find(string? path)
    {
        if (string.IsNullOrEmpty(path)) return null;
        try
        {
            if (!File.Exists(path)) return null;
            var res = ModernizationTools.ParseResult(File.ReadAllText(path), ModernizationTools.BenchKind);
            if (res is null || res.Status != "pass" || res.Arms.Count == 0) return null;
            var arm = res.Arms.FirstOrDefault(a => a.Name == "on") ?? res.Arms[0];
            return new Last(path, res.Started, arm.FpsAvg);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    // bench-v1 -> the relay's "bench". Only fields the result has are sent: the relay ignores invalid values, but a missing one is
    // not a zero. null when the text is not a bench-v1 result with an arm.
    public static JsonObject? Payload(string json)
    {
        try
        {
            using var doc = JsonDocument.Parse(json);
            var r = doc.RootElement;
            if (r.ValueKind != JsonValueKind.Object || !r.TryGetProperty("arms", out var arms) || arms.ValueKind != JsonValueKind.Array) return null;
            var list = new JsonArray();
            foreach (var a in arms.EnumerateArray().Where(a => a.ValueKind == JsonValueKind.Object))
            {
                var o = new JsonObject();
                if (Str(a, "name") is { Length: > 0 } n) o["name"] = n;
                foreach (var k in new[] { "fps_avg", "fps_p1", "hitch_p99_ms", "hitch_max_ms", "over_1000" })
                    if (a.TryGetProperty(k, out var v) && v.ValueKind == JsonValueKind.Number && v.TryGetDouble(out var d)) o[k] = k == "over_1000" ? JsonValue.Create((int)d) : JsonValue.Create(d);
                if (o.Count > 0) list.Add(o);
            }
            if (list.Count == 0) return null;
            var bench = new JsonObject();
            if (DateTime.TryParse(Str(r, "started"), CultureInfo.InvariantCulture, DateTimeStyles.AdjustToUniversal | DateTimeStyles.AssumeUniversal, out var t))
                bench["started"] = t.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'", CultureInfo.InvariantCulture);
            if (Str(r, "version") is { Length: > 0 } ver) bench["version"] = ver;
            var mode = Str(r, "mode");
            bench["mode"] = mode is "quick" or "compare" ? mode : list.Count >= 2 ? "compare" : "quick";
            bench["noise"] = r.TryGetProperty("noise", out var nz) && nz.ValueKind == JsonValueKind.True;
            bench["arms"] = list;
            return bench;
        }
        catch (JsonException) { return null; }
    }

    // the report zip's extra entry: the result file, as benchmark/<name>
    public static SendLogs.Item? ZipItem(Last? last)
    {
        if (last is null) return null;
        try { var f = new FileInfo(last.Path); return f.Exists ? new SendLogs.Item(f.FullName, "benchmark/" + f.Name, f.Length, f.LastWriteTime) : null; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    static string Str(JsonElement e, string name) => e.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? "" : "";
}
