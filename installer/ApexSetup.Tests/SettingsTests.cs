using ApexSetup;

// settings.json: two windows that both have it open, one held or damaged when it is read.
static class SettingsTests
{
    public static void Run(Action<bool, string> check)
    {
        var root = Directory.CreateTempSubdirectory("ApexSettingsTest-").FullName;
        var oldLocal = Paths.LocalAppData;
        var oldDelay = Fs.RetryDelay;
        Paths.LocalAppData = Path.Combine(root, "Local");
        Fs.RetryDelay = TimeSpan.FromMilliseconds(5);
        var file = Path.Combine(Paths.Data, "settings.json");
        try
        {
            new LauncherSettings { BackupsDir = @"D:\My backups", IgnoredConflicts = ["a", "b"] }.Save();
            var (player, admin) = (LauncherSettings.Load(), LauncherSettings.Load());
            admin.ApexBeta = true;
            admin.IgnoredFindings.Add("x");
            admin.Save();
            player.NavCompact = true;
            player.IgnoredConflicts.Remove("a");
            player.Save();
            check(LauncherSettings.Load() is { ApexBeta: true, NavCompact: true, BackupsDir: @"D:\My backups" } both && both.IgnoredFindings.SequenceEqual(["x"]) && both.IgnoredConflicts.SequenceEqual(["b"]),
                "settings: what the administrator window chose stays when the player's window saves its own change");
            player.ApexBeta = true;
            player.Save();
            player.ApexBeta = false;
            player.BackupsDir = null;
            player.Save();
            check(LauncherSettings.Load() is { ApexBeta: false, NavCompact: true, BackupsDir: null }, "settings: a choice taken back is saved too");

            new LauncherSettings { BackupsDir = @"D:\My backups", ApexBeta = true }.Save();
            check(LauncherSettings.Load() is { NavCompact: false, IgnoredFindings.Count: 0 }, "settings: ones made anew are written whole");
            LauncherSettings held;
            using (new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.None)) held = LauncherSettings.Load();
            var said = held.Unread && !LauncherSettings.Load().Unread;
            held.HealthLevel = 0.5;
            held.Save();
            check(said && held.BackupsDir is null && LauncherSettings.Load() is { BackupsDir: @"D:\My backups", ApexBeta: true, HealthLevel: 0.5 }, "settings: a file held when it was read keeps the player's choices");

            File.WriteAllText(file, "{ \"BackupsDir\": \"D:");
            var broken = LauncherSettings.Load();
            broken.NavCompact = true;
            broken.Save();
            check(File.Exists(file + ".corrupt") && LauncherSettings.Load().NavCompact, "settings: a damaged file is kept as .corrupt and a new one started");
        }
        finally
        {
            Fs.RetryDelay = oldDelay;
            Paths.LocalAppData = oldLocal;
            try { Directory.Delete(root, true); } catch (IOException) { }
        }
    }
}
