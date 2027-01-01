using System.Text.Json;

namespace ApexSetup;

// The launcher's own choices, in %LOCALAPPDATA%\Apex Launcher\settings.json (the language stays in language.txt; start
// with Windows is the Run key itself, LauncherInstall.RunsAtStartup).
public sealed class LauncherSettings
{
    // (off by default: Play asks first. A new name, so the old FixSafeAutomatically, on for everyone, is not carried over)
    public bool FixWithoutAsking { get; set; }
    public bool InstallUpdatesOnPlay { get; set; } = true;
    public bool ApexBeta { get; set; }                    // Apex Radiance (and the launcher) from the beta channel's -beta. releases
    public bool BetaAsked { get; set; }                   // the beta invitation was answered
    public string BetaNewsSeen { get; set; } = "";       // the beta whose news were acknowledged
    public bool HideWhilePlaying { get; set; } = true;
    public string? BackupsDir { get; set; }               // the Backups folder the player chose (Backups.Root)
    public int? MergeScripts { get; set; }                // the last way chosen for script mods in a merge (MergeDialog)
    public bool ExperienceRestore { get; set; } = true;   // a save's own options are taken back when the game closes
    public bool ReportsDeleteSent { get; set; } = true;   // the captures and crash files a report sent go to the Recycle Bin once it arrives
    public double? HealthLevel { get; set; }               // the crystal's colour after the last full check, shown at start until the new one is done
    public bool WelcomedBack { get; set; }
    public bool DesktopShortcut { get; set; } = true;
    public bool OpenModFiles { get; set; } = true;        // offered in "Open with" for .package and .sims3pack
    public string HomePicture { get; set; } = "gallery"; // the picture on top of Home: "gallery", "household" or "none"
    public int HomePictureStrength { get; set; } = 100;   // how strongly it shows, 30 to 100 (%)
    public string Backdrop { get; set; } = "mica";        // the window's background: "mica", "micaalt", "acrylic" or "solid"
    public string Theme { get; set; } = "amethyst";       // the colours (Design/Themes.cs), or "windows" for Windows' accent
    public string Mode { get; set; } = "system";          // "system" (as Windows), "dark" or "light"
    public DateTime? SessionDismissed { get; set; }      // the start of the last session whose "closed on its own" note was closed on Home
    public string RelayUrl { get; set; } = "";            // the Send logs relay; empty = RelayClient.DefaultBaseUrl
    public List<string> WorldFavourites { get; set; } = new();             // the Worlds screen: favourites by file name,
    public Dictionary<string, DateTime> WorldsPlayed { get; set; } = new(); // when a new game was last started in each,
    public string WorldPlace { get; set; } = "all";                        // what it lists (MainWindow.WorldPlaces)
    public string WorldSort { get; set; } = "name";                        // and in which order: "name", "added" or "played"
    public bool NavCompact { get; set; }                // the side pane kept to its icons (the toggle at its top)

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
