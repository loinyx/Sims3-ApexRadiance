// A download whose connection breaks, against a made-up server: taken up where it stopped, whole again when the server cannot,
// fetched once more when it arrives damaged, and no half file left when it fails.
using System.Net;
using System.Security.Cryptography;
using ApexSetup;

static class DownloadTests
{
    // a body that breaks after some bytes, as a dropped connection does
    sealed class Broken(byte[] data, int after) : MemoryStream(data)
    {
        public override ValueTask<int> ReadAsync(Memory<byte> to, CancellationToken ct = default) =>
            Position >= after ? throw new IOException("reset", new System.Net.Sockets.SocketException(10054))
            : base.ReadAsync(to[..(int)Math.Min(to.Length, after - Position)], ct);
    }

    // the test's own files, told as 100 pieces of 1000 bytes in all, one of them taken back and sent again
    sealed class Pieces(ISource files) : ISource
    {
        public long Bytes => 100_000;
        public Action<long>? Got { get; set; }
        public Task<(List<(string Src, string Dest)> Files, string Version)> FetchAsync(string c, Game g, string docs, CancellationToken ct)
        {
            for (var i = 0; i < 50; i++) Got!(1000);
            Got!(-1000);
            Got!(1000);
            return files.FetchAsync(c, g, docs, ct);
        }
    }

    // (reports on the calling thread: Progress<T> would post them later)
    sealed class Now(Action<Progress> on) : IProgress<Progress> { public void Report(Progress p) => on(p); }

    public static void Run(Action<bool, string> check)
    {
        var (http, unit) = (Releases.Http, Releases.BackoffUnit);
        var dir = Directory.CreateTempSubdirectory("ApexDownloadTest-").FullName;
        try
        {
            Releases.BackoffUnit = TimeSpan.Zero;
            var data = new byte[300_000];
            new Random(7).NextBytes(data);
            var asset = new Asset("mod.zip", "https://github.com/x/y/releases/download/v1/mod.zip", Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant(), data.Length);
            var file = Path.Combine(dir, asset.Name);
            var asked = new List<long?>();
            long got = 0;
            // each answer: from which byte the client asks, and what it gets
            Exception? Try(Func<int, long, HttpResponseMessage> answer, Asset? a = null)
            {
                asked.Clear();
                got = 0;
                Releases.Http = new HttpClient(new StubHandler((r, i) =>
                {
                    var from = r.Headers.Range?.Ranges.Single().From;
                    asked.Add(from);
                    return answer(i, from ?? 0);
                }));
                try { Releases.DownloadAsync(a ?? asset, dir, default, n => got += n).GetAwaiter().GetResult(); return null; } catch (Exception e) { return e; }
            }
            bool Whole() => got == data.Length && File.Exists(file) && File.ReadAllBytes(file).AsSpan().SequenceEqual(data);
            HttpResponseMessage Rest(long from, int? breaks = null)
            {
                var rest = data[(int)from..];
                return new(from > 0 ? HttpStatusCode.PartialContent : HttpStatusCode.OK) { Content = new StreamContent(breaks is { } b ? new Broken(rest, b) : new MemoryStream(rest)) };
            }

            var e = Try((i, from) => Rest(from, i < 2 ? 100_000 : null));
            check(e is null && Whole() && asked.SequenceEqual([null, 100_000, 200_000]), $"download: a connection that breaks twice goes on where it stopped ({string.Join(", ", asked)}) {e?.Message}");

            e = Try((i, _) => Rest(0, i == 0 ? 100_000 : null));
            check(e is null && Whole(), "download: a server that sends the whole file again is taken from the start");

            e = Try((i, from) => i switch { 0 => Rest(0, data.Length), 1 => new(HttpStatusCode.RequestedRangeNotSatisfiable), _ => Rest(from) });
            check(e is null && Whole() && asked.Count == 3 && asked[2] is null, "download: a line that broke after the last byte ends whole");

            e = Try((_, from) => Rest(from, 1000));
            check(e is not null && Engine.IsNetwork(e) && asked.Count == 3 && !File.Exists(file), $"download: after three broken lines it fails as the network, with no half file left ({asked.Count})");

            byte[] bad = [.. data]; bad[5] ^= 1;
            e = Try((i, _) => new(HttpStatusCode.OK) { Content = new ByteArrayContent(i == 0 ? bad : data) });
            check(e is null && Whole() && asked.Count == 2, "download: a damaged file is fetched once more");
            e = Try((_, _) => new(HttpStatusCode.OK) { Content = new ByteArrayContent(bad) });
            check(e is SetupException { Key: var key } && key.Contains("is damaged") && asked.Count == 2 && !File.Exists(file), "download: damaged twice, it is told and not kept");

            e = Try((_, _) => new(HttpStatusCode.NotFound));
            check(e is HttpRequestException && asked.Count == 1, "download: a file that is not there fails at once");

            // the install's progress follows the bytes: never back, near its end when they are all here
            var bin = Path.Combine(dir, "The Sims 3", "Game", "Bin");
            Directory.CreateDirectory(bin);
            File.WriteAllText(Path.Combine(bin, "TS3.exe"), "exe");
            var running = Games.IsRunning;
            Games.IsRunning = () => false;
            var seen = new List<Progress>();
            try
            {
                Engine.InstallAsync(new Game(Path.Combine(dir, "The Sims 3"), bin, "TS3.exe", Edition.EA, "1.69.47"), [Components.Apex, Components.S3ss],
                    new Pieces(new FakeSource(Path.Combine(dir, "payload"))), new Now(seen.Add), Path.Combine(dir, "Docs")).GetAwaiter().GetResult();
            }
            finally { Games.IsRunning = running; }
            var part = seen.Select(p => p.Fraction).ToList();
            var copy = part[seen.FindIndex(p => p.Text == "Copying {0}")];
            check(part.SequenceEqual(part.Order()) && seen.Count(p => p.Text == "Downloading {0}") > 20 && Math.Abs(part[seen.FindLastIndex(p => p.Text == "Downloading {0}")] - Engine.Downloaded) < 0.02 && copy == Engine.Downloaded && part[^1] == 1,
                $"progress: the install's follows the bytes that come ({seen.Count(p => p.Text == "Downloading {0}")} steps)");
        }
        finally
        {
            (Releases.Http, Releases.BackoffUnit) = (http, unit);
            try { Directory.Delete(dir, true); } catch (IOException) { }
        }
    }
}
