// Offline checks of a report carrying the benchmark: the checkbox and button rules by kind of problem, bench-v1 -> the relay's "bench",
// the result file in the zip, and nothing attached when unchecked.
using System.IO.Compression;
using System.Net;
using System.Text;
using System.Text.Json.Nodes;
using ApexSetup;
using static ApexSetup.ReportBench;

static class ReportBenchTests
{
    sealed class Fake(Func<HttpRequestMessage, (HttpStatusCode, string)> f) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage r, CancellationToken ct)
        {
            var (c, b) = f(r);
            return Task.FromResult(new HttpResponseMessage(c) { Content = new StringContent(b, Encoding.UTF8, "application/json") });
        }
    }

    const string Compare = """{"schema":1,"status":"pass","version":"1.2","started":"2026-12-01T10:00:00+02:00","mode":"compare","noise":true,"arms":[{"name":"on","fps_avg":60.5,"fps_p1":40,"hitch_p99_ms":30,"hitch_max_ms":200,"over_250":1,"over_1000":0},{"name":"off","fps_avg":55,"fps_p1":35,"hitch_p99_ms":40,"hitch_max_ms":300,"over_250":3,"over_1000":1}]}""";

    public static void Run(Action<bool, string> check)
    {
        // checkbox default and button by kind of problem
        check(AttachByDefault(ProblemKind.Performance, true) && !AttachByDefault(ProblemKind.Performance, false), "report bench: attached by default for a performance report that has a result");
        check(new[] { ProblemKind.NotSure, ProblemKind.Crash, ProblemKind.Looks }.All(k => !AttachByDefault(k, true)), "report bench: other kinds start unchecked");
        check(OfferRun(ProblemKind.Performance, true) && !OfferRun(ProblemKind.Performance, false) && !OfferRun(ProblemKind.Crash, true) && !OfferRun(ProblemKind.NotSure, true), "report bench: Run benchmark first only for performance and with the tool");

        // bench-v1 -> bench
        var p = Payload(Compare)!;
        var arms = p["arms"]!.AsArray();
        check(p["started"]!.GetValue<string>() == "2026-12-01T08:00:00Z" && p["version"]!.GetValue<string>() == "1.2" && p["mode"]!.GetValue<string>() == "compare" && p["noise"]!.GetValue<bool>(), "report bench: header fields (UTC start, version, mode, noise)");
        check(arms.Count == 2 && arms[0]!["name"]!.GetValue<string>() == "on" && arms[1]!["name"]!.GetValue<string>() == "off" && arms[1]!["fps_avg"]!.GetValue<double>() == 55
            && arms[0]!["hitch_max_ms"]!.GetValue<double>() == 200 && arms[1]!["over_1000"]!.GetValue<int>() == 1 && arms[0]!["fps_p1"]!.GetValue<double>() == 40 && arms[0]!["hitch_p99_ms"]!.GetValue<double>() == 30, "report bench: two arms mapped");
        check(arms[0]!.AsObject().ContainsKey("over_250") == false, "report bench: only the relay's fields");
        var q = Payload("""{"schema":1,"status":"pass","arms":[{"name":"on","fps_avg":61}]}""")!;
        var qa = q["arms"]![0]!.AsObject();
        check(q["mode"]!.GetValue<string>() == "quick" && q["noise"]!.GetValue<bool>() == false && !q.ContainsKey("started") && !q.ContainsKey("version") && qa.Count == 2 && qa["fps_avg"]!.GetValue<double>() == 61 && !qa.ContainsKey("fps_p1"),
            "report bench: one arm is quick, missing fields are left out, not zero");
        check(Payload("{}") is null && Payload("not json") is null && Payload("""{"arms":[]}""") is null, "report bench: no arms, no bench");

        var dir = Path.Combine(Path.GetTempPath(), "ReportBench-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(dir);
        try
        {
            var file = Path.Combine(dir, "benchmark-20261201-100000.json");
            File.WriteAllText(file, Compare);
            var last = Find(file);
            check(last is not null && last.FpsAvg == 60.5 && last.Started == new DateTime(2026, 12, 1, 8, 0, 0, DateTimeKind.Utc), "report bench: the last result is found with its date and FPS");
            var failed = Path.Combine(dir, "fail.json");
            File.WriteAllText(failed, Compare.Replace("\"pass\"", "\"fail\""));
            check(Find(null) is null && Find(Path.Combine(dir, "gone.json")) is null && Find(failed) is null, "report bench: no stored, missing or failed result = no checkbox");

            // in the zip, scrubbed like a log; not there when not attached
            var logs = new List<SendLogs.Item>();
            using (var z = ZipFile.OpenRead(SendLogs.Zip(dir, logs, [], "h", [], ZipItem(last) is { } it ? [it] : [])))
            {
                var e = z.GetEntry("benchmark/benchmark-20261201-100000.json");
                check(e is not null && new StreamReader(e.Open()).ReadToEnd().Contains("\"fps_avg\":60.5") && z.GetEntry("manifest.txt") is { } m && new StreamReader(m.Open()).ReadToEnd().Contains("benchmark/benchmark-20261201-100000.json"), "report bench: the result JSON is in the zip and its manifest");
            }
            check(ZipItem(null) is null, "report bench: nothing attached, no zip item");
            var plain = SendLogs.Zip(Path.Combine(dir, "plain"), logs, [], "h", []);
            using (var z = ZipFile.OpenRead(plain)) check(!z.Entries.Any(x => x.FullName.StartsWith("benchmark/")), "report bench: unchecked, nothing of it in the zip");

            // the create request: "bench" only when given
            var zip = Path.Combine(dir, "r.zip");
            File.WriteAllBytes(zip, new byte[10]);
            var bodies = new List<string>();
            var relay = new RelayClient(new HttpClient(new Fake(r =>
            {
                if (r.RequestUri!.AbsolutePath == "/v1/reports" && r.Method == HttpMethod.Post) bodies.Add(r.Content!.ReadAsStringAsync().Result);
                return r.RequestUri.AbsolutePath switch
                {
                    "/v1/reports" => (HttpStatusCode.OK, "{\"report_id\":\"r1\",\"upload_url\":\"https://up.test/x\"}"),
                    "/x" => (HttpStatusCode.OK, ""),
                    _ => (HttpStatusCode.OK, "{\"issue_url\":\"https://github.com/o/r/issues/9\",\"report_id\":\"r1\"}"),
                };
            })), "https://relay.test/");
            check(relay.Send("t", "apex", "T", "B", zip, default, null, p).GetAwaiter().GetResult().Ok && relay.Send("t", "apex", "T", "B", zip).GetAwaiter().GetResult().Ok, "report bench: both sends go through");
            var with = JsonNode.Parse(bodies[0])!;
            check(with["bench"]?["mode"]?.GetValue<string>() == "compare" && with["bench"]!["arms"]!.AsArray().Count == 2 && with["target"]!.GetValue<string>() == "apex", "report bench: the create request carries bench");
            check(!JsonNode.Parse(bodies[1])!.AsObject().ContainsKey("bench"), "report bench: no bench key when not attached");
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }
}
