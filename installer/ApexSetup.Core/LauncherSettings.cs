using System.Text.Json;

namespace ApexSetup;

// The launcher's own choices, in %LOCALAPPDATA%\Apex Launcher\settings.json (the language stays in language.txt; start
// with Windows is the Run key itself, LauncherInstall.RunsAtStartup).
public sealed class LauncherSettings
{
    // (off by default: Play asks first. A new name, so the old FixSafeAutomatically, on for everyone, is not carried over)
    public bool FixWithoutAsking { get; set; }
    public bool InstallUpdatesOnPlay { get; set; } = true;
    public bool HideWhilePlaying { get; set; } = true;
    public string? BackupsDir { get; set; }               // the Backups folder the player chose (Backups.Root)
    public int? MergeScripts { get; set; }                // the last way chosen for script mods in a merge (MergeDialog)
    public bool ExperienceRestore { get; set; } = true;
    public bool ReportsDeleteSent { get; set; } = true;   // the captures and crash files a report sent go to the Recycle Bin once it arrives   // a save's own options are taken back when the game closes
    public bool WelcomedBack { get; set; }
    public bool DesktopShortcut { get; set; } = true;
    public string HomePicture { get; set; } = "gallery"; // the picture on top of Home: "gallery", "household" or "none"
    public int HomePictureStrength { get; set; } = 100;   // how strongly it shows, 30 to 100 (%)
    public string Backdrop { get; set; } = "mica";        // the window's background: "mica", "micaalt", "acrylic" or "solid"
    public string Theme { get; set; } = "amethyst";       // the colours (Design/Themes.cs), or "windows" for Windows' accent
    public string Mode { get; set; } = "system";          // "system" (as Windows), "dark" or "light"
    public DateTime? SessionDismissed { get; set; }      // the start of the last session whose "closed on its own" note was closed on Home
    public string RelayUrl { get; set; } = "";            // the Send logs relay; empty = RelayClient.DefaultBaseUrl
    public DateTime? LastToolRunAt { get; set; }          // the last Modernization tool run that passed (Health's tools card)
    public string? LastBenchPath { get; set; }            // the result JSON of the last passed benchmark (a report can attach it)
    public string? LastToolRunText { get; set; }          // and what it said, as shown ("Benchmark: 61 FPS average")
    public bool NavCompact { get; set; }                  // the side pane kept to its icons (the toggle at its top)

    // the game options chosen before the game ever wrote Options.ini, by its Documents folder: set once the game has made it
    public Dictionary<string, Dictionary<string, string>> PendingOptions { get; set; } = new();

    public List<string> IgnoredConflicts { get; set; } = new(); // mod conflicts the player does not want to see again (ModConflict.Id)
    public List<string> IgnoredFindings { get; set; } = new();  // and every other finding of Health (Health.Item.Id)

    static string FilePath => Path.Combine(Paths.Data, "settings.json");

    public static LauncherSettings Load()
    {
        try { return File.Exists(FilePath) ? JsonSerializer.Deserialize(File.ReadAllText(FilePath), SetupJson.Default.LauncherSettings) ?? new() : new(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException) { return new(); }
    }

    public void Save()
    {
        try
        {
            Directory.CreateDirectory(Paths.Data);
            Fs.WriteAtomic(FilePath, JsonSerializer.Serialize(this, SetupJson.Default.LauncherSettings));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }
}
