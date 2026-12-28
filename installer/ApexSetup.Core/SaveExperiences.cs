using System.Runtime.CompilerServices;
using System.Text.Json;

namespace ApexSetup;

// A save's own experience: the mod profile it plays with, and the game's options (lifespan, seasons, supernaturals...)
// and graphics it plays with. The game keeps those options in one Options.ini for every save, so Play writes the save's
// values there before the game starts and, by choice, puts the earlier ones back when the game closes.
public sealed class SaveExperience
{
    public string? ModProfile { get; set; }                  // null: the mods as they are
    public Dictionary<string, string> Game { get; set; } = new(StringComparer.OrdinalIgnoreCase);     // Options.ini [options] keys
    public Dictionary<string, string> Graphics { get; set; } = new(StringComparer.OrdinalIgnoreCase); // the same file's graphics keys
    public bool Off { get; set; }                            // turned off: kept, but Play leaves the game as it is
    [System.Text.Json.Serialization.JsonIgnore] public bool Empty => ModProfile is null && Game.Count == 0 && Graphics.Count == 0;
}

// What Play changed for a save, kept until the game closes (also across a launcher restart) to put the options back
public sealed class SaveExperienceApplied
{
    public string Save { get; set; } = "";
    public string Docs { get; set; } = "";
    public Dictionary<string, string?> Before { get; set; } = new(StringComparer.OrdinalIgnoreCase); // null: the key was absent
    public Dictionary<string, string> Wrote { get; set; } = new(StringComparer.OrdinalIgnoreCase);    // the save's values Play put in place
}

// The mods Play switched for a save's profile, kept until the game closes (also across a launcher restart) to put them back
public sealed class SaveExperienceMods
{
    public string Docs { get; set; } = "";
    public string? Was { get; set; }            // the profile in use before
    public List<string> On { get; set; } = [];  // turned on by Play (ModFile.Rel)
    public List<string> Off { get; set; } = []; // turned off by it
}

public sealed class SaveExperiencesFile
{
    public Dictionary<string, SaveExperience> Saves { get; set; } = new(StringComparer.OrdinalIgnoreCase); // by save folder name
    public SaveExperienceApplied? Applied { get; set; }
    public SaveExperienceMods? Mods { get; set; }
}

public static class SaveExperiences
{
    public enum Group { Aging, PetAging, Seasons, Moon, Supernatural, Town, Autonomy, Graphics }
    public enum Kind { Toggle, Days, Level }

    // every option the game keeps in Options.ini [options] that a save can have of its own, by group
    public static readonly (string Key, Group Group, Kind Kind)[] Options =
    [
        ("enableaging", Group.Aging, Kind.Toggle),
        ("agingstagelengthbaby", Group.Aging, Kind.Days), ("agingstagelengthtoddler", Group.Aging, Kind.Days),
        ("agingstagelengthchild", Group.Aging, Kind.Days), ("agingstagelengthteen", Group.Aging, Kind.Days),
        ("agingstagelengthyoungadult", Group.Aging, Kind.Days), ("agingstagelengthadult", Group.Aging, Kind.Days),
        ("agingstagelengthelder", Group.Aging, Kind.Days), ("aginginterval", Group.Aging, Kind.Level),
        ("agingstagelengthpuppy", Group.PetAging, Kind.Days), ("agingstagelengthdogadult", Group.PetAging, Kind.Days),
        ("agingstagelengthdogelder", Group.PetAging, Kind.Days), ("agingstagelengthkitten", Group.PetAging, Kind.Days),
        ("agingstagelengthcatadult", Group.PetAging, Kind.Days), ("agingstagelengthcatelder", Group.PetAging, Kind.Days),
        ("agingstagelengthfoal", Group.PetAging, Kind.Days), ("agingstagelengthhorseadult", Group.PetAging, Kind.Days),
        ("agingstagelengthhorseelder", Group.PetAging, Kind.Days),
        ("springenabled", Group.Seasons, Kind.Toggle), ("springlength", Group.Seasons, Kind.Days),
        ("summerenabled", Group.Seasons, Kind.Toggle), ("summerlength", Group.Seasons, Kind.Days),
        ("fallenabled", Group.Seasons, Kind.Toggle), ("falllength", Group.Seasons, Kind.Days),
        ("winterenabled", Group.Seasons, Kind.Toggle), ("winterlength", Group.Seasons, Kind.Days),
        ("rainenabled", Group.Seasons, Kind.Toggle), ("snowenabled", Group.Seasons, Kind.Toggle),
        ("hailenabled", Group.Seasons, Kind.Toggle), ("fogenabled", Group.Seasons, Kind.Toggle),
        ("iscelcius", Group.Seasons, Kind.Toggle),
        ("enablelunarcycle", Group.Moon, Kind.Toggle), ("lunarcyclelength", Group.Moon, Kind.Days),
        ("enablelunarphase", Group.Moon, Kind.Toggle), ("lunarphaselength", Group.Moon, Kind.Days),
        ("enablevampires", Group.Supernatural, Kind.Toggle), ("enablewerewolves", Group.Supernatural, Kind.Toggle),
        ("enablefairies", Group.Supernatural, Kind.Toggle), ("enablewitches", Group.Supernatural, Kind.Toggle),
        ("enabletombresets", Group.Supernatural, Kind.Toggle),
        ("enablestoryprogression", Group.Town, Kind.Toggle), ("enablecelebrities", Group.Town, Kind.Toggle),
        ("enableoptoutceleb", Group.Town, Kind.Toggle), ("enablepets", Group.Town, Kind.Toggle),
        ("enablehorses", Group.Town, Kind.Toggle),
        ("autonomylevel", Group.Autonomy, Kind.Level), ("petautonomylevel", Group.Autonomy, Kind.Level),
        ("disableautonomyforselectedsim", Group.Autonomy, Kind.Toggle),
        ("drawdistance", Group.Graphics, Kind.Level), ("lightingquality", Group.Graphics, Kind.Level),
        ("simquality", Group.Graphics, Kind.Level), ("texturequality", Group.Graphics, Kind.Level),
        ("treequality", Group.Graphics, Kind.Level), ("terrainquality", Group.Graphics, Kind.Level),
        ("visualeffects", Group.Graphics, Kind.Level), ("generalreflections", Group.Graphics, Kind.Level),
        ("edgesmoothing", Group.Graphics, Kind.Level), ("advancedrendering", Group.Graphics, Kind.Toggle),
        ("animationsmoothing", Group.Graphics, Kind.Toggle), ("objecthiding", Group.Graphics, Kind.Toggle),
    ];

    public static bool IsGraphics(string key) => Options.Any(o => o.Key.Equals(key, StringComparison.OrdinalIgnoreCase) && o.Group == Group.Graphics);

    static string FilePath => Path.Combine(Paths.Data, "save-experiences.json");

    // to show: a file that can't be read now shows as none
    public static SaveExperiencesFile Load()
    {
        try { return ForChange(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { Engine.Log(e); return new(); }
    }

    // to change and store: a file held a moment (an antivirus scan) is tried again and then fails, so nothing is stored
    // over the others' experiences; only one that is not JSON starts anew, its copy kept beside it (one per time it happens)
    static SaveExperiencesFile ForChange()
    {
        if (!File.Exists(FilePath)) return new();
        string text = "";
        Fs.Retry(() => text = File.ReadAllText(FilePath));
        try { return JsonSerializer.Deserialize(text, SetupJson.Default.SaveExperiencesFile) ?? new(); }
        catch (JsonException e)
        {
            Engine.Log(e);
            try { File.Copy(FilePath, $"{FilePath}.corrupt-{DateTime.Now:yyyyMMdd-HHmmss}", false); } catch (Exception x) when (x is IOException or UnauthorizedAccessException) { Engine.Log(x); }
            return new();
        }
    }

    static void Store(SaveExperiencesFile f)
    {
        Directory.CreateDirectory(Paths.Data);
        Fs.WriteAtomic(FilePath, JsonSerializer.Serialize(f, SetupJson.Default.SaveExperiencesFile));
    }

    public static SaveExperience Of(string save) => Load().Saves.TryGetValue(save, out var e) ? e : new();

    // an empty experience is no experience: the save plays with the game's options
    [MethodImpl(MethodImplOptions.Synchronized)]
    public static void Set(string save, SaveExperience e)
    {
        var f = ForChange();
        if (e.Empty) f.Saves.Remove(save); else f.Saves[save] = e;
        Store(f);
    }

    // a save renamed or duplicated by the launcher keeps (or copies) its experience
    [MethodImpl(MethodImplOptions.Synchronized)]
    public static void Renamed(string from, string to, bool copy = false)
    {
        var f = ForChange();
        if (!f.Saves.TryGetValue(from, out var e)) return;
        f.Saves[to] = e;
        if (!copy) f.Saves.Remove(from);
        Store(f);
    }

    // the game's value of each option now (null: not in the file)
    public static Dictionary<string, string?> Now(string docs)
    {
        var text = File.Exists(Engine.OptionsIni(docs)) ? GameSettings.ReadText(Engine.OptionsIni(docs)) : "";
        return Options.ToDictionary(o => o.Key, o => GameSettings.IniValue(text, "options", o.Key)?.Trim(), StringComparer.OrdinalIgnoreCase);
    }

    // one choice of a save's experience, the rest of it as it is now
    public static void Change(string save, Action<SaveExperience> change)
    {
        var e = ForChange().Saves.TryGetValue(save, out var own) ? own : new();
        change(e);
        Set(save, e);
    }

    // when an experience was last changed
    public static DateTime Written => File.GetLastWriteTimeUtc(FilePath);

    // the game's options of one half (game or graphics) as they are now: what a save takes when it gets its own
    public static Dictionary<string, string> Snapshot(string docs, bool graphics) =>
        Now(docs).Where(kv => kv.Value is not null && IsGraphics(kv.Key) == graphics)
            .ToDictionary(kv => kv.Key, kv => kv.Value!, StringComparer.OrdinalIgnoreCase);

    // after the save was played: what the player changed in the game's options since Play put the save's in place is kept
    // as the save's own (only that: what was edited on the save's page meanwhile stays, and a key it no longer has is left)
    [MethodImpl(MethodImplOptions.Synchronized)]
    public static void Capture(string save, string docs, IReadOnlyDictionary<string, string> wrote)
    {
        var f = ForChange();
        if (!f.Saves.TryGetValue(save, out var e) || e.Game.Count + e.Graphics.Count == 0) return;
        var now = Now(docs);
        var changed = false;
        foreach (var (key, put) in wrote)
            if (now.GetValueOrDefault(key) is { } v && !GameSettings.Same(v, put) && (IsGraphics(key) ? e.Graphics : e.Game) is var half && half.ContainsKey(key))
                (half[key], changed) = (v, true);
        if (changed) Store(f);
    }

    // what Play would change in Options.ini for this experience: key, the game's value now, the save's
    public static List<(string Key, string? From, string To)> Changes(SaveExperience e, IReadOnlyDictionary<string, string?> now) =>
        e.Game.Concat(e.Graphics).Where(kv => !GameSettings.Same(now.GetValueOrDefault(kv.Key), kv.Value))
            .Select(kv => (kv.Key, now.GetValueOrDefault(kv.Key), kv.Value)).ToList();

    // writes the save's options (a first copy of Options.ini is kept, as Game settings does) and records the values they
    // replaced, so Restore can put them back when the game closes
    [MethodImpl(MethodImplOptions.Synchronized)]
    public static int Apply(string save, string docs, SaveExperience e, bool remember)
    {
        var path = Engine.OptionsIni(docs);
        if (!File.Exists(path)) return 0;
        var now = Now(docs);
        var changes = Changes(e, now);
        var wrote = e.Game.Concat(e.Graphics).ToDictionary(kv => kv.Key, kv => kv.Value, StringComparer.OrdinalIgnoreCase);
        if (wrote.Count == 0) return 0;
        var f = ForChange();
        // (a restore still due from a session that ended unseen keeps its older values, even when this Play is not to go
        // back: they are the player's own)
        var pending = f.Applied is { } old && old.Docs == docs;
        if (!remember && !pending && changes.Count == 0) return 0;
        var before = pending ? f.Applied!.Before : new Dictionary<string, string?>(StringComparer.OrdinalIgnoreCase);
        // (every option the save has, also one that is the same now: one the player changes in game goes back too)
        foreach (var key in wrote.Keys) before.TryAdd(key, now.GetValueOrDefault(key));
        if (remember || pending) f.Applied = new SaveExperienceApplied { Save = save, Docs = docs, Before = before, Wrote = wrote };
        // (the record first: Options.ini never holds the save's values with nothing to put the player's back)
        Store(f);
        if (changes.Count == 0) return 0;
        var text = GameSettings.ReadText(path);
        foreach (var c in changes) text = GameSettings.WithIni(text, "options", c.Key, c.To);
        GameSettings.Keep(path, GameSettings.DocsCopies(docs));
        GameSettings.WriteText(path, text);
        return changes.Count;
    }

    // (off the window's thread, while the window may store a choice)
    [MethodImpl(MethodImplOptions.Synchronized)]
    static void KeepMods(SaveExperienceMods? m) { var f = ForChange(); if (f.Mods is null && m is null) return; f.Mods = m; Store(f); }

    // the player switched to a profile by hand: what a save's profile changed before is no longer put back
    public static void ForgetMods() => KeepMods(null);

    // The mods of a save's profile in place, for Play. Recorded before they move, as the options are: none stays switched with
    // nothing to put it back. What an earlier Play switched and is still to go back stays in the record.
    public static List<ModFile> PutMods(string docs, string profile, ModProfiles.Plan plan)
    {
        var due = ForChange().Mods is { } m && m.Docs.Equals(docs, StringComparison.OrdinalIgnoreCase) ? m : null;
        var was = due is null ? ModProfiles.Active() : due.Was;
        void Record(IEnumerable<ModFile> turnedOn, IEnumerable<ModFile> turnedOff)
        {
            var (on, off) = (turnedOn.Select(x => x.Rel).ToList(), turnedOff.Select(x => x.Rel).ToList());
            static IEnumerable<string> But(IEnumerable<string>? a, IEnumerable<string>? b) => (a ?? []).Except(b ?? [], StringComparer.OrdinalIgnoreCase);
            KeepMods(new() { Docs = docs, Was = was, On = [.. But(due?.On, off), .. But(on, due?.Off)], Off = [.. But(due?.Off, on), .. But(off, due?.On)] });
        }
        Record(plan.TurnOn, plan.TurnOff);
        List<ModFile> done;
        try { done = ModProfiles.Apply(plan.TurnOn, plan.TurnOff, docs, profile); }
        catch { KeepMods(due); throw; }
        ModProfiles.SetActive(profile);
        // (a mod whose place was taken moved under another name; one that stayed off is not the save's to turn off after it)
        if (done.Count < plan.TurnOn.Count + plan.TurnOff.Count || done.Any(d => !plan.TurnOn.Concat(plan.TurnOff).Any(p => p.Rel == d.Rel))) Record(done.Where(d => d.Enabled), done.Where(d => !d.Enabled));
        return done;
    }

    // The mods as they were before Play switched them (one changed since is left as it is), and the profile in use then. The
    // record goes once they are back: a file held open, or a stopped switch still to be answered, leaves it for the next time.
    public static List<ModFile> RestoreMods(IReadOnlyList<ModFile> mods)
    {
        if (ForChange().Mods is not { } m) return [];
        var on = mods.Where(x => !x.Enabled && m.Off.Contains(x.Rel, StringComparer.OrdinalIgnoreCase)).ToList();
        var off = mods.Where(x => x.Enabled && m.On.Contains(x.Rel, StringComparer.OrdinalIgnoreCase)).ToList();
        List<ModFile> done = [];
        if (on.Count + off.Count > 0)
        {
            ModProfiles.CheckCanSwitch();
            try { done = ModProfiles.Apply(on, off, m.Docs, m.Was, activate: true); }
            catch (SetupException) { KeepMods(null); throw; } // (another version stands at a mod's place: it would fail every time)
        }
        ModProfiles.SetActive(m.Was);
        KeepMods(null);
        return done;
    }

    // the options Play replaced, put back (what the player changed in game was kept by Capture first)
    [MethodImpl(MethodImplOptions.Synchronized)]
    public static int Restore()
    {
        var f = ForChange();
        if (f.Applied is not { } a) return 0;
        var path = Engine.OptionsIni(a.Docs);
        var n = 0;
        if (File.Exists(path))
        {
            var text = GameSettings.ReadText(path);
            foreach (var (key, was) in a.Before)
            {
                // (a key Options.ini did not have before Play goes again: it would hold the save's value for every save)
                text = was is null ? GameSettings.WithoutIni(text, "options", key) : GameSettings.WithIni(text, "options", key, was);
                n++;
            }
            GameSettings.WriteText(path, text);
        }
        f.Applied = null;
        Store(f);
        return n;
    }
}
