using System.Diagnostics;

namespace ApexSetup;

// The launcher is one file: .NET unpacks its libraries into %TEMP%\.net\ApexLauncher\<hash> and loads most of them only
// when first needed. A launcher left open for days (in the tray, started with Windows) lost the ones it had not loaded yet
// to disk cleaners and Storage Sense, which delete old files in %TEMP%: installing an update then missed
// System.IO.Compression.ZipFile, told to the player as their antivirus. (At start .NET puts a deleted file back, so the
// damage only shows in a launcher that stays open.) The libraries of that folder are held open for reading while the
// launcher runs, so nothing can delete them; loading them still works (a load only reads).
static class RuntimeFiles
{
    static readonly List<FileStream> Held = new();

    public static void Hold()
    {
        try
        {
            // the unpacked folder: where the libraries already loaded came from (Assembly.Location is empty and the base
            // directory is the exe's for a single-file app), the one with the launcher's deps.json
            var exeDir = Path.GetDirectoryName(Environment.ProcessPath);
            string? dir = null;
            foreach (ProcessModule m in Process.GetCurrentProcess().Modules)
            {
                var d = Path.GetDirectoryName(m.FileName);
                if (d is not null && !string.Equals(d, exeDir, StringComparison.OrdinalIgnoreCase) && File.Exists(Path.Combine(d, "ApexLauncher.deps.json"))) { dir = d; break; }
            }
            if (dir is null) return; // (not unpacked: a build run from its own folder)
            foreach (var f in Directory.EnumerateFiles(dir, "*.dll", SearchOption.AllDirectories))
            {
                try { Held.Add(new FileStream(f, FileMode.Open, FileAccess.Read, FileShare.Read)); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            }
        }
        catch (Exception e) { App.Log(e); } // (the hold is a safeguard: never a reason not to start)
    }
}
