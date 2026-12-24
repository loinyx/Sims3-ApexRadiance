// Offline check of "Cancel and undo" (Engine.InstallAsync's token) on a fake Game\Bin and Documents folder in %TEMP%.
using ApexSetup;

static class CancelInstallTests
{
    // (reports on the calling thread: Progress<T> would post them later)
    sealed class Now(Action<Progress> on) : IProgress<Progress> { public void Report(Progress p) => on(p); }

    public static void Run(Action<bool, string> check)
    {
        var root = Path.Combine(Path.GetTempPath(), "ApexCancelTest-" + Guid.NewGuid().ToString("N")[..8]);
        var (running, placed) = (Games.IsRunning, Engine.Placed);
        Games.IsRunning = () => false;
        try
        {
            string[] all = [Components.Apex, Components.Bridge, Components.Loader, Components.Modernization];
            // the cancel that comes as the copies start, after the first file is in place, and as the settings are fixed
            foreach (var when in new[] { "Copying {0}", "placed", "Fixing incompatible settings" })
            {
                var dir = Path.Combine(root, when.Split(' ')[0]);
                var (game, docs) = (Path.Combine(dir, "The Sims 3"), Path.Combine(dir, "Docs"));
                var bin = Path.Combine(game, "Game", "Bin");
                Directory.CreateDirectory(bin);
                Directory.CreateDirectory(docs);
                File.WriteAllText(Path.Combine(bin, "TS3.exe"), "exe");
                File.WriteAllText(Path.Combine(docs, "Options.ini"), "gpu=real");
                var g = new Game(game, bin, "TS3.exe", Edition.EA, "1.69.47");
                using var cancel = new CancellationTokenSource();
                Engine.Placed = _ => { if (when == "placed") cancel.Cancel(); };
                RestorePoints.Scope? point = null;
                Exception? thrown = null;
                try
                {
                    using (point = RestorePoints.Begin(bin, "Install {0}", "test"))
                        Engine.InstallAsync(g, all, new FakeSource(Path.Combine(dir, "payload")), new Now(p => { if (p.Text == when) cancel.Cancel(); }), docs, cancel.Token).GetAwaiter().GetResult();
                }
                catch (OperationCanceledException e) { thrown = e; }
                check(thrown is not null, $"cancel ({when}): the install stops");
                if (thrown is not null && point.Committed is { } p) check(RestorePoints.Restore(bin, p, docs).Count == 0, $"cancel ({when}): what went in is taken back out");
                check(!File.Exists(Path.Combine(bin, "ApexRadiance.asi")) && !Directory.Exists(Path.Combine(bin, ".trex")) && Scan.Run(g, docs) is { ApexVersion: null, Layer: Layer.Native },
                    $"cancel ({when}): the game is as it was");
            }
        }
        finally
        {
            (Games.IsRunning, Engine.Placed) = (running, placed);
            try { Directory.Delete(root, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
    }
}
