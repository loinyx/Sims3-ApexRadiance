using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;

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
    public bool NavCompact { get; set; }                // the side pane kept to its icons (the toggle at its top)

    // the game options chosen before the game ever wrote Options.ini, by its Documents folder: set once the game has made it
    public Dictionary<string, Dictionary<string, string>> PendingOptions { get; set; } = new();

    public List<string> IgnoredConflicts { get; set; } = new(); // mod conflicts the player does not want to see again (ModConflict.Id)
    public List<string> IgnoredFindings { get; set; } = new();  // and every other finding of Health (Health.Item.Id)

    static string FilePath => Path.Combine(Paths.Data, "settings.json");

    [JsonIgnore] public bool Unread { get; private set; } // settings.json could not be opened: these are the defaults, not the player's

    // the values as this copy last read or wrote them; null for settings made here, which Save writes whole
    JsonObject? _was;
    JsonObject Values() => JsonSerializer.SerializeToNode(this, SetupJson.Default.LauncherSettings)!.AsObject();

    // The file as it is now, null without one. One held a moment (an antivirus scan) is tried again; one that is not JSON is
    // kept aside as settings.json.corrupt.
    static LauncherSettings? Read()
    {
        if (!File.Exists(FilePath)) return null;
        var text = "";
        Fs.Retry(() => text = File.ReadAllText(FilePath));
        try { return JsonSerializer.Deserialize(text, SetupJson.Default.LauncherSettings); }
        catch (JsonException e)
        {
            Engine.Log(new InvalidDataException("settings.json could not be read; kept as settings.json.corrupt", e));
            File.Move(FilePath, FilePath + ".corrupt", true);
            return null;
        }
    }

    public static LauncherSettings Load()
    {
        LauncherSettings? s = null;
        try { s = Read(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); s = new() { Unread = true }; }
        s ??= new();
        s._was = s.Values();
        return s;
    }

    // Only what changed here since it was read goes into the file: the administrator window writes it too, and settings that
    // could not be read (the defaults shown) must not take the place of the player's own.
    public void Save()
    {
        try
        {
            Directory.CreateDirectory(Paths.Data);
            var (mine, all) = (Values(), this);
            if (_was is { } was && Read() is { } now)
            {
                var values = now.Values();
                foreach (var (key, value) in mine)
                    if (!JsonNode.DeepEquals(value, was[key])) values[key] = value?.DeepClone();
                all = values.Deserialize(SetupJson.Default.LauncherSettings)!;
            }
            Fs.Retry(() => Fs.WriteAtomic(FilePath, JsonSerializer.Serialize(all, SetupJson.Default.LauncherSettings)));
            _was = mine;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); }
    }
}
