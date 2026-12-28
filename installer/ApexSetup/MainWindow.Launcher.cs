using System.Diagnostics;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using static ApexSetup.Strings;

namespace ApexSetup;

// Apex Launcher's own screens (Home, Mods, Worlds, Saves, Health, What's new, Settings), Play and the play session, and
// the administrator window for changes the game folder needs it for. The install wizard and Repair or remove are the
// screens Setup had (MainWindow.xaml.cs).
public sealed partial class MainWindow
{
    const int Home = 8, ModsScreen = 9, WorldsScreen = 10, SavesScreen = 11, HealthScreen = 12, NewsScreen = 13, SettingsScreen = 14;
    LauncherSettings _settings = LauncherSettings.Load(); // (read again when the administrator window closes)
    List<Health.Item> _healthAll = [], _health = []; // (all a check found, and without what the player ignored)
    HealthState _healthState;
    DateTime _checked;
    List<ModFile> _mods = [];
    HashSet<string> _modLooks = new(StringComparer.OrdinalIgnoreCase);
    bool _modsLoaded, _modsLoading;
    Session? _session;
    bool _starting, _playWaits;
    Process? _maintenance;
    Tray? _tray;
    Crystal? _homeCrystal, _healthCrystal;

    string Docs => _game is { } g ? Scan.DocumentsFor(g) : "";
    public static bool Maintenance => Elevation.IsElevated && Elevation.Parse(Environment.GetCommandLineArgs()).Bin is not null;

    // ---------- refresh ----------

    void RefreshLauncher()
    {
        WindowTitle.Text = Maintenance ? T("Apex Launcher (administrator)") : "Apex Launcher";
        HealthBadgeNow();
        switch (_step)
        {
            case Home: BuildHome(); break;
            case ModsScreen: FillMods(); break;
            case WorldsScreen: BuildWorlds(); break;
            case SavesScreen: FillSaves(retry: true); break;
            case HealthScreen: BuildHealth(); break;
            case NewsScreen: BuildNews(); break;
            case SettingsScreen: BuildSettings(); break;
            case GalleryScreen: if (!_behind) BuildGallery(); break;
            case GameSettingsScreen: BuildGameSettings(); break;
            case WizardSettings: BuildWizardSettings(); break;
        }
    }

    // Compat, Verify and the mod checks, run again (Check now, after a change, at start)
    // (off the window's thread: the saves, caches, script error logs and the conflict scan take seconds; the screens are
    // filled again when it is done, and a newer check replaces an older one still running)
    ConflictCheck? _conflicts;
    int _healthRun;
    bool _healthChecking, _healthAgain, _savesRecovered;
    Task _healthDone = Task.CompletedTask;
    // (the task ends when this check's result is in _health; Play awaits it, the rest let it run)
    Task CheckHealth()
    {
        if (_game is not { } g || _state is not { } s) { SetHealth([]); return Task.CompletedTask; }
        // (one check at a time: quick clicks through the screens asked for a full one each; the one running is followed by one more)
        if (_healthChecking && _healthDone is { IsCompleted: false } running) { _healthAgain = true; return running; }
        _healthAgain = false;
        var run = ++_healthRun;
        var done = new TaskCompletionSource();
        _healthDone = done.Task;
        var (docs, apex, mods) = (Docs, _latest.GetValueOrDefault(Releases.Apex), _modsLoaded ? _mods.ToList() : null);
        if (_conflicts is null || _conflicts.Offline != _offline) _conflicts = new ConflictCheck { Offline = _offline, Ignored = _settings.IgnoredConflicts };
        var conflicts = _conflicts;
        _healthChecking = true;
        // (the mods are read here when the Mods screen has not read them yet: Health checks them either way)
        List<ModFile>? read = null;
        _ = Task.Run(List<Health.Item>? () =>
        {
            try
            {
                // (a merge cut off during its move, by a closed window or a crash: its originals go back before anything reads the mods or the game starts)
                try { ModMerge.Recover(docs); } catch (Exception e) when (e is IOException or UnauthorizedAccessException or SetupException) { App.Log(e); }
                // (the same for a change to a save, until it has run: it waits while the game runs or a change is being made)
                if (!_savesRecovered && !Maintenance) _savesRecovered = SaveCopies.Recover(docs);
                if (mods is null) try { mods = read = Mods.List(g, docs, kinds: false); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
                return Health.Gather(g, s, docs, apex, mods, mods is null ? null : conflicts);
            }
            catch (Exception e) { App.Log(e); return null; }
        }).ContinueWith(t =>
        {
            if (!DispatcherQueue.TryEnqueue(() =>
            {
                try
                {
                    if (run != _healthRun) return;
                    _healthChecking = false;
                    // (asked again while it ran: the files changed since it started, so its result is stale; the next one sets it)
                    if (_healthAgain) return;
                    if (read is not null && !_modsLoaded) _mods = read; // (for Show in Mods; the Mods screen still reads its own)
                    SetHealth(t.Result ?? _healthAll); // (a check that failed keeps the last findings: an empty list would read "Every check passed")
                    _checked = DateTime.Now;
                    if (t.Result is not null)
                    {
                        _fullChecked = true;
                        if (_settings.HealthLevel != LevelNow) { _settings.HealthLevel = LevelNow; _settings.Save(); }
                    }
                    // (only the screens that show health are built again: Mods and the Gallery keep what the player is doing)
                    // (Worlds, What's new and Settings show none: rebuilt, they would close an open list or cut a slider's drag)
                    if (_step is Home or HealthScreen or SavesScreen) RefreshLauncher();
                    else HealthBadgeNow();
                }
                finally
                {
                    // (the next check is started before this one says it is done: HealthReady then waits for it, not for a stale result)
                    if (_healthAgain) _ = CheckHealth();
                    done.TrySetResult();
                }
            })) done.TrySetResult();
        });
        return done.Task;
    }

    bool IsIgnored(Health.Item i) => _settings.IgnoredFindings.Contains(i.Id);

    void SetHealth(List<Health.Item> all)
    {
        _healthAll = all;
        _health = all.Where(i => !IsIgnored(i)).ToList();
        _healthState = Health.StateOf(_health);
    }

    // waits for the newest health check, also one started while waiting
    async Task HealthReady()
    {
        while (true) { var t = _healthDone; await t; if (t == _healthDone) return; }
    }

    // ---------- Home ----------

    // how much needs attention, for the crystal's colour: nothing is 0, a blocked game 1; warnings fill the way between
    // (1 or 2 small ones a yellow-green, about 4 yellow, 8 or more orange)
    // (at start the quick list, without the mod conflicts, shows first: until the full check is done the colour is the last full
    // check's, so the crystal does not change colour a few seconds after the launcher opens)
    double HealthLevel => _healthState == HealthState.Blocked ? 1 : !_fullChecked && _settings.HealthLevel is { } last ? last : LevelNow;
    double LevelNow => _health.Count(i => i.Finding.Severity != Severity.Info) is var n && n == 0 ? 0 : Math.Min(0.8, 0.15 + n * 0.08);
    bool _fullChecked;

    // the crystal's colour, at an alpha (0 to 255)
    Windows.UI.Color StateTint(byte alpha)
    {
        var c = Crystal.ColorAt(HealthLevel);
        return Windows.UI.Color.FromArgb(alpha, (byte)(c.X * 255), (byte)(c.Y * 255), (byte)(c.Z * 255));
    }

    // the card's own grey with a little of the state's colour, opaque: a fade from a transparent colour turns into a band of
    // the pure colour (the brush blends the colour before its transparency)
    Windows.UI.Color CardTint(double amount)
    {
        var t = StateTint(255);
        byte Mix(byte card, byte c) => (byte)Math.Round(card + (c - card) * amount);
        var card = Tone("Card");
        return Windows.UI.Color.FromArgb(255, Mix(card.R, t.R), Mix(card.G, t.G), Mix(card.B, t.B));
    }

    string HealthTitle() => _healthState switch
    {
        HealthState.Blocked => T("Apex Radiance can't start"),
        HealthState.NeedsYou => _health.Count(i => i.Finding.Severity != Severity.Info) is var n && n == 1 ? T("1 thing to look at") : T("{0} things to look at", _health.Count(i => i.Finding.Severity != Severity.Info)),
        _ => T("Ready to play"),
    };

    List<string> Screenshots(int n) => Gallery.List(Docs).Where(p => !p.Video).Take(n).Select(p => p.Path).ToList();

    // a pack's own icon from the player's install (its game definition file), else its short code on its colour
    static FrameworkElement PackBadge(Pack p, string? dir, double size)
    {
        // the pack's own icon; one without (none shipped, or a folder moved) takes the base game's from the folder above, and
        // if that is missing too the badge goes: no placeholder shapes
        var b = new Border { Width = size, Height = size };
        ToolTipService.SetToolTip(b, p.Name);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, p.Name);
        if (dir is null) { b.Visibility = Visibility.Collapsed; return b; }
        _ = Task.Run(() => Expansions.Icon(dir) ?? (Path.GetDirectoryName(dir) is { } up ? Expansions.Icon(up) : null)).ContinueWith(async t =>
        {
            if (await SaveCard.ImageOf(t.Result) is { } img) b.Child = new Image { Source = img, Width = size, Height = size };
            else b.Visibility = Visibility.Collapsed;
        }, TaskScheduler.FromCurrentSynchronizationContext());
        return b;
    }

    static Windows.UI.Color PackColor(string code) => code switch
    {
        "EP1" => Rgb(0x3E, 0x6E, 0x8E), "EP2" => Rgb(0x7A, 0x5A, 0x2E), "EP3" => Rgb(0x5B, 0x3F, 0x7A), "EP4" => Rgb(0x3F, 0x7A, 0x5B),
        "EP5" => Rgb(0x8A, 0x4E, 0x3A), "EP6" => Rgb(0x7A, 0x3F, 0x62), "EP7" => Rgb(0x3F, 0x4A, 0x7A), "EP8" => Rgb(0x4E, 0x7A, 0x3F),
        "EP9" => Rgb(0x7A, 0x6A, 0x2E), "EP10" => Rgb(0x2E, 0x6E, 0x7A), _ => Rgb(0x4A, 0x4F, 0x6E),
    };
    static Windows.UI.Color Rgb(byte r, byte g, byte b) => Windows.UI.Color.FromArgb(255, r, g, b);

    // ---------- Play and the session ----------

    // Play starts the game as it is; update (Update and play) puts the ready updates in first. Nothing is installed
    // without that choice.
    async Task PlayAsync(string? save, bool update = false)
    {
        if (_game is not { } g || !await LastPlayEnded()) return;
        if (Playing || _session is not null) { await Message(T("The Sims 3 is already running"), T("Switch to the game, or close it and press Play again.")); return; }
        // (the game closed, but its launcher or the RTX Remix bridge is still open)
        if (Games.IsRunning()) { await Message(T("Close The Sims 3 to continue"), T("The game, its launcher and the RTX Remix bridge have to be closed while files change.")); return; }
        if (_starting) return; // (a second press while the first is still checking Health)
        _starting = true;
        try { await StartChecked(g, save, update); }
        finally { _starting = false; }
    }

    // False when there is nothing to do: work is on, or a Play is under way. While the game is open that is for the caller to
    // say. When it has closed its watch is still seeing whether it restarts on its own, about 20 s, and the launcher then puts
    // things back: a press meanwhile waits for that (Play says so); one that is overtaken by another start ends here.
    async Task<bool> LastPlayEnded()
    {
        if (_busy || _playWaits || _starting && _session is null) return false;
        if (_session is not { Live: false } ended) return true;
        _playWaits = true;
        if (_step == Home) BuildHome();
        try { while (_starting && (_session is null || _session == ended && !ended.Live)) await Task.Delay(250); }
        finally { _playWaits = false; if (_step == Home) BuildHome(); }
        return !_starting && !_busy;
    }

    // Home's update button: the ready updates in the install card, then the done screen; the game is not started
    async Task UpdateOnlyAsync()
    {
        if (_game is null || !await LastPlayEnded()) return;
        var ups = WelcomeUpdates();
        if (ups.Count == 0) { _launcherUpdate?.Install(); return; } // (the launcher's own alone: it restarts at once)
        if (_running || _session is not null || Games.IsRunning()) { await Message(T("The Sims 3 is already running"), T("Close the game, then install the updates.")); return; }
        _wizardFlow = _updatingOnly = true;
        try { await InstallAsync(ups); }
        // (the done screen keeps the install card's layout: leaving it ends the flow, WizardChrome)
        finally { _updatingOnly = false; if (_step != DoneStep) _wizardFlow = false; }
        if (WelcomeUpdates().Count == 0) _launcherUpdate?.Install(); // (last, once the others went in: it restarts the launcher)
    }

    async Task StartChecked(Game g, string? save, bool update)
    {
        await KitAskFirst(g);
        if (update && WelcomeUpdates() is { Count: > 0 } pending && await UpdatesFirst(pending) is var go && go != true)
        {
            if (go is null) return; // (Cancel)
            update = false; // (Play without updating)
        }
        _playAnyway = false;
        if (update && WelcomeUpdates() is { Count: > 0 } ups2)
        {
            var ups = ups2;
            // (in the card, as an install: then straight to the game, from Home, with no done screen in between)
            _wizardFlow = _updatingForPlay = true;
            try { await InstallAsync(ups); }
            finally { _wizardFlow = _updatingForPlay = false; }
            if (WelcomeUpdates().Count > 0 && !_playAnyway) { if (_step is InstallStep or DoneStep) Show(Home); return; } // (it failed or was cancelled: its card said why)
            Show(Home);
        }
        // Play waits only for the checks that decide the start; the full check (mod conflicts, saves, script errors) runs
        // in the background and fills Health when it is done
        var (docs, apex) = (Docs, _latest.GetValueOrDefault(Releases.Apex));
        Task<List<Health.Item>> BeforePlay() => _state is { } s ? Task.Run(() => Health.Gather(g, s, docs, apex, beforePlay: true).Where(i => !IsIgnored(i)).ToList()) : Task.FromResult(new List<Health.Item>());
        var found = await BeforePlay();
        // the safe fixes (each keeps a copy of the file it changes): offered before the start, made without asking only when
        // the player chose that in Settings. Never an administrator prompt from Play: where the game's folder needs one, they
        // wait on Health. A fix that fails does not stop the start.
        var fix = false;
        if (found.Where(i => i.Finding.CanFix).ToList() is { Count: > 0 } fixable && (Elevation.IsElevated || DryRun || Elevation.CanWrite(g.Bin)))
        {
            if (_settings.FixWithoutAsking) fix = true;
            else if (await FixesFirst(fixable) is { } yes) fix = yes;
            else return; // (Cancel)
        }
        if (fix && await Guarded(() => { Engine.CheckWritable(); foreach (var x in Compat.Check(g, Scan.Run(g)).Where(x => x.CanFix)) x.Fix!(); },
                T("Fixed"), null, "Fix incompatible settings"))
        {
            RefreshGame(); // (starts the full check too)
            found = await BeforePlay();
        }
        else _ = CheckHealth();
        if (Health.StateOf(found) == HealthState.Blocked)
        {
            var first = found.First(Health.StopsApex).Finding;
            var r = await ShowDialog(new ContentDialog
            {
                Tag = "!triangle-alert", Title = T("One thing before you play"), Content = T(first.Text, first.Args) + "\n\n" + T("The game starts without Apex Radiance until this is fixed."),
                PrimaryButtonText = T("Open Health"), SecondaryButtonText = T("Play anyway"), CloseButtonText = T("Cancel"), DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
            });
            if (r == ContentDialogResult.Primary) { Show(HealthScreen); return; }
            if (r != ContentDialogResult.Secondary) return;
        }
        if (!await ExperienceFirst(save)) return;
        await StartGameAsync(g, save);
    }

    // the launcher's colour theme, light or dark, into Apex's own menu: it reads it when the game starts and while it runs
    void MenuTheme(Game? g = null)
    {
        if ((g ?? _game) is { } game && !DryRun) Engine.SetMenuTheme(Scan.DocumentsFor(game), Design.Theme.Of(_settings.Theme).MenuColours(_light));
    }

    async Task StartGameAsync(Game g, string? save)
    {
        Process p;
        if (!await BackupsBeforePlay()) return;
        PlayPendingOptions(g);
        if (!await ExperienceApply()) return;
        MenuTheme(g);
        // (the EA app copy waits for the EA app to start it: busy meanwhile, so no install starts under it)
        _busy = true;
        // (the direct EA app start needs Apex Radiance loaded before the game reads its arguments: the wininet.dll loader
        // the launcher installs loads it that early; another loader may load it too late, and the save would start paused)
        var apexVersion = Scan.Loaders(g.Bin).Contains("wininet.dll", StringComparer.OrdinalIgnoreCase) ? _state?.ApexVersion : null;
        var id = Launch.NewSessionId();
        App.Event("Play", $"session {id}, {g.Edition} copy, {(save is null ? "no save chosen" : "save " + save)}, Apex Radiance {_state?.ApexVersion ?? "not installed"}");
        var docs = Docs;
        _ = Task.Run(() => SendLogsMods.Write(Paths.Data, docs, SendLogsMods.AtPlay)); // (the mods this session starts with, for Send logs after a crash)
        try { p = await Task.Run(() => Launch.Start(g, save, apexVersion, id, docs.Length > 0 ? Launch.BridgeLogDir(docs) : null)); }
        catch (Exception e) { _busy = false; App.Event("Play", $"session {id} did not start: {e.Message}"); App.Log(e); ExperienceAfter(); await Message(T("The game did not start"), ErrorText(e)); return; }
        _busy = false;
        var session = _session = new Session(p, Docs, id);
        App.Event("Play", $"session {id} started, pid {session.Pid}");
        _running = true;
        if (_settings.HideWhilePlaying) { TrayShow(T("Apex Launcher · The Sims 3 is running")); AppWindow.Hide(); }
        RefreshAll();
        var info = await session.WatchAsync(new Progress<Session>(s =>
        {
            _tray?.Show(T("The Sims 3 · {0} · {1} MB", Duration(s.Played), s.MemoryBytes >> 20));
            if (_step == Home && Environment.TickCount64 % 30000 < 5000) BuildHome(); // (the playing time on Home, now and then)
        }));
        App.Event("Play", $"session {id} ended: {info.End}, exit code 0x{info.ExitCode:X8}, played {(int)info.Played.TotalHours}:{info.Played:mm\\:ss}, memory peak {info.PeakBytes >> 20} MB");
        // (kept for Health's last sessions, and for Mods' "new since last play")
        // (off the window's thread: a normal end deletes the cache copy, which can take a while)
        try { await Task.Run(() => SessionHistory.Add(info, docs)); ModViewPrefs.LastPlay = info.Started + info.Played; } catch (Exception e) { App.Log(e); }
        KitSession(info.Started);
        _session = null;
        _running = Games.IsRunning();
        _gameOpen = _running && GameOpenNow();
        ExperienceAfter();
        PlayPendingOptions(g);
        AppWindow.Show();
        Activate();
        _tray?.Hide();
        RefreshGame(); // (starts the full check too)
        RefreshAll();
        if (!_running) AutoBackup(BackupMoment.Close);
        if (Session.ShouldOffer(info, _state?.RestartHost ?? false))
        {
            var low = info.End == SessionEnd.LowMemory;
            var again = await Confirm(low ? T("You saved and quit with memory running low") : T("The game closed unexpectedly"),
                low ? T("Starting again frees the memory. The game opens where you saved.") : T("Your last save is safe. You can open it again and go on from there."),
                T("Open this save again"));
            // (the save played, unless the player saved another one during the session; with its own experience again)
            var reopen = Saves.Newest(Docs) is { } last && (save is null || last.LastPlayed >= info.Started) ? last.Name : save;
            if (again && reopen is not null)
            {
                _xpPlay = SaveExperiences.Of(reopen) is { Empty: false, Off: false } x ? (reopen, x) : null;
                await StartGameAsync(g, reopen);
            }
        }
    }

    void TrayShow(string tip)
    {
        _tray ??= new Tray(Path.Combine(AppContext.BaseDirectory, "Assets", "apex.ico"), () => DispatcherQueue.TryEnqueue(() => { AppWindow.Show(); Activate(); }),
            () => [(T("Open Apex Launcher"), () => DispatcherQueue.TryEnqueue(() => { AppWindow.Show(); Activate(); })),
                   (T("Quit"), () => DispatcherQueue.TryEnqueue(QuitFromTray))]);
        _tray.Show(tip);
    }

    // the same questions and refusal as closing the window
    void QuitFromTray()
    {
        var asks = !_busy && !_savesBusy && AskLeaveMerge(() => QuitForNewerCopy());
        if (!asks && QuitForNewerCopy()) return;
        AppWindow.Show();
        Activate();
        if (!asks) SayBusy();
    }

    // (over the work's own dialog it would close that one and leave the window free while files move)
    void SayBusy()
    {
        if (_dialog is null) _ = Message(T("The launcher is applying changes"), T("Don't close the launcher until it finishes."));
    }

    static string Duration(TimeSpan t) => t.TotalHours >= 1 ? $"{(int)t.TotalHours}:{t.Minutes:00}:{t.Seconds:00}" : $"{t.Minutes}:{t.Seconds:00}";

    // ---------- the administrator window ----------

    // A change to the game's files: made here when this copy may write there, else in the administrator window, opened on
    // the same screen (Components: with the choices made here, applied there at once); this window waits, hidden, and reads
    // the game again when it closes. False when the change was not made here (the caller stops).
    // drivers: NVIDIA's and AMD's driver settings (Smooth Motion, AFMF) are machine-wide and always need it
    // updates: the list of an update or a repair, the only thing carried then (TakeChoices installs it alone)
    // act: an action of Repair or remove, confirmed here and done there at once (DoAsync)
    async Task<bool> CanChangeHere(string screen, bool drivers = false, IReadOnlyList<string>? updates = null, string? act = null)
    {
        // (a dry run changes nothing and refuses in place: it never asks Windows for administrator)
        if (_game is not { } g || Elevation.IsElevated || DryRun || (!drivers && Elevation.CanWrite(g.Bin))) return true;
        if (Environment.ProcessPath is not { } exe) return true;
        var carry = screen == "components" || act is not null;
        if (!await Confirm(T("Administrator permission needed"), carry
                ? T("Windows will ask for permission. Then your changes are applied in a separate window.")
                : T("Windows will ask for permission. Then this screen opens in a separate window."), T("Continue"))) return false;
        string? choices = null;
        var plan = act is not null ? new() { ["do"] = act } : updates is null ? ChoicesNow() : new Dictionary<string, string> { ["updates"] = string.Join(",", updates) };
        if (updates?.Contains(Components.S3pp) == true && _s3ppArchive is { } patch) plan["s3pparchive"] = patch;
        try { if (carry) choices = Elevation.SaveChoices(plan); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
        _maintenance = Elevation.StartMaintenance(exe, g.Bin, screen, choices);
        if (_maintenance is null) { await Message(T("Nothing was changed"), T("Windows did not get your permission. Try again and choose Yes when it asks.")); return false; }
        var first = act is null && carry && FirstInstall;
        AppWindow.Hide();
        // (busy: a second start of the launcher shows this window again, and two windows must not change the same game)
        _busy = true;
        RefreshAll();
        try { await _maintenance.WaitForExitAsync(); } catch (Exception e) { App.Log(e); }
        _busy = false;
        _maintenance = null;
        // (what was chosen there: the Stable or Beta channel, what Health ignores, a beta's news read, the colours)
        var was = _settings;
        if (LauncherSettings.Load() is { Unread: false } now) _settings = now;
        _conflicts = null; // (it holds the ignored conflicts as they were)
        if ((was.Theme, was.Mode, was.Backdrop) != (_settings.Theme, _settings.Mode, _settings.Backdrop)) { Design.DesignSystem.Apply(_settings.Theme); ApplyMode(); ThemeChanged(); }
        if (_settings.ApexBeta != was.ApexBeta) _ = SetApexChannel(_settings.ApexBeta);
        AppWindow.Show();
        Activate();
        _modsLoaded = false;
        RefreshGame(); // (starts the full check too)
        // (a first install that did not happen there, closed or failed: the choices stay, and it is said)
        var none = first && FirstInstall;
        if (!none) _defaultsFor = null;
        // (the administrator window's Finish closes it; this window then opens on Home, as Finish does here)
        if (!FirstInstall) Show(Home);
        else RefreshAll();
        if (none) await Message("Apex Radiance", T("Apex Radiance is not installed in this game.")); // (not "nothing was changed": what went in can have been kept there)
        return false;
    }

    // what Components shows now, for the administrator window (TakeChoices)
    Dictionary<string, string> ChoicesNow()
    {
        var d = new Dictionary<string, string>
        {
            ["renderer"] = _renderer, ["mod"] = B(ModToggle.IsOn), ["modexp"] = B(_modExp), ["s3ss"] = B(S3ssToggle.IsOn),
            ["mono"] = B(MonoToggle.IsOn), ["s3pp"] = B(S3ppToggle.IsOn), ["restart"] = B(RestartToggle.IsOn), ["channel"] = B(_channelChosen),
        };
        if (_smoothWant is { } sm) d["smooth"] = B(sm);
        if (_afmfWant is { } af) d["afmf"] = B(af);
        if (_fpsWant is { } fps) d["fps"] = fps.ToString(System.Globalization.CultureInfo.InvariantCulture);
        if (_s3ppArchive is { } a && _s3ppFor == _game?.Bin) d["s3pparchive"] = a;
        if (FirstInstall && _gsFor == _game?.Bin) foreach (var (k, v) in GameSettingsChanges().Where(c => GameSettings.InBin(c.Key))) d["game." + k] = v;
        return d;
        static string B(bool b) => b ? "1" : "0";
    }

    // the administrator window started with a launcher's choices: they go on Components; true when there were some
    bool TakeChoices()
    {
        var d = Elevation.Choices(Environment.GetCommandLineArgs());
        if (d.Count == 0 || _game is null) return false;
        if (d.TryGetValue("do", out var act)) { _ = DoAsync(act); return false; }
        if (_step != ComponentsStep) return false;
        if (d.TryGetValue("s3pparchive", out var a) && File.Exists(a)) { _s3ppArchive = a; _s3ppFor = _game.Bin; }
        // (an update or a repair: those components alone, of the ones the launcher knows)
        if (d.TryGetValue("updates", out var only))
        {
            // (none, as a repair that keeps a test build: only the settings' fixes)
            _ = InstallAsync(only.Split(',').Where(Components.All.Contains).ToList(), only: true);
            return false;
        }
        bool On(string k) => d.TryGetValue(k, out var v) && v == "1";
        if (d.TryGetValue("renderer", out var r) && r is RDxvk or RBridge or RNative or RKeep) _renderer = r;
        _channelChosen = On("channel");
        ModToggle.IsOn = On("mod");
        _modExp = On("modexp");
        (_modExp ? ModExperimental : ModStable).IsChecked = true;
        S3ssToggle.IsOn = On("s3ss");
        MonoToggle.IsOn = On("mono");
        S3ppToggle.IsOn = On("s3pp");
        if (RestartToggle.IsEnabled) RestartToggle.IsOn = On("restart");
        if (d.ContainsKey("smooth")) _smoothWant = On("smooth");
        if (d.ContainsKey("afmf")) _afmfWant = On("afmf");
        if (d.TryGetValue("fps", out var f) && int.TryParse(f, System.Globalization.NumberStyles.Integer, System.Globalization.CultureInfo.InvariantCulture, out var fps)) _fpsWant = fps;
        LoadGameSettings();
        foreach (var (k, v) in d.Where(x => x.Key.StartsWith("game.", StringComparison.Ordinal))) _gsWant[k["game.".Length..]] = v;
        RefreshAll();
        return true;
    }
    // Repair or remove's action, confirmed before Windows asked
    Task DoAsync(string act) => act.Split(':', 2) switch
    {
        ["uninstall"] => UninstallAll(ask: false),
        ["remove", var c] when Components.All.Contains(c) => RemoveAsync(c, ask: false),
        ["restore", var name] when RestorePoints.List(_game!.Bin).FirstOrDefault(p => Path.GetFileName(p.Dir) == name) is { } p => RestoreAsync(p, ask: false),
        _ => Task.CompletedTask,
    };
    static bool DryRun => Environment.GetEnvironmentVariable("APEX_SETUP_DRY_RUN") == "1";

    // the screen the administrator window opens on
    int MaintenanceScreen(string? screen) => screen switch { "manage" => Manage, "welcome" => Welcome, "health" => HealthScreen, _ => ComponentsStep };

    // a click on the sidebar item already highlighted (Settings while Repair or remove is open): back to that screen
    void OnNavInvoked(NavigationView sender, NavigationViewItemInvokedEventArgs args)
    {
        if (args.InvokedItemContainer?.Tag is not string tag || !int.TryParse(tag, out var to)) return;
        DispatcherQueue.TryEnqueue(() =>
        {
            if (_step != to && !_busy && to >= Home) Show(to);
        });
    }

    // ---------- Worlds ----------

    void BuildWorlds()
    {
        var host = ScreenWorlds;
        host.Children.Clear();
        var head = (StackPanel)Col(Heading(T("Worlds")));
        if (_game is not { } g) { host.Children.Add(Muted(T("Choose the game first."))); return; }
        var worlds = Worlds.List(g, Docs);
        head.Children.Add(Muted(T("{0} worlds you can start a new game in", worlds.Count)));
        host.Children.Add(head);
        foreach (var (kind, label) in new[] { (WorldKind.BaseGame, T("The Sims 3")), (WorldKind.Expansion, T("From your expansions")), (WorldKind.Store, T("From the store")), (WorldKind.Custom, T("Custom worlds")) })
        {
            var list = worlds.Where(w => w.Kind == kind).ToList();
            if (list.Count == 0) continue;
            host.Children.Add(new TextBlock { Text = label, FontSize = 16, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 8, 0, 0) });
            var wrap = new CardGrid { MinItemWidth = 240 };
            var installed = Expansions.Installed(g);
            foreach (var w in list)
            {
                var card = new Border { Style = (Style)Application.Current.Resources["ApexCard"], Padding = new Thickness(0), CornerRadius = new CornerRadius(12) };
                var col = new StackPanel();
                var pic = new Grid { Height = 150, Background = Res("ApexPillBrush"), CornerRadius = new CornerRadius(12, 12, 0, 0) };
                pic.SizeChanged += (_, e) => { var h = Math.Round(e.NewSize.Width * 0.56); if (Math.Abs(pic.Height - h) > 1) pic.Height = h; }; // (the picture keeps its shape as the card widens)
                var world = w;
                var packOf = w.Pack is { } wp ? Expansions.All.First(p => p.Short == wp) : null;
                var smallBadge = packOf is null ? null : PackBadge(packOf, installed.FirstOrDefault(x => x.Pack == packOf).Dir, 28);
                if (smallBadge is not null) smallBadge.Visibility = Visibility.Collapsed;
                _ = Task.Run(() => Worlds.Picture(world)).ContinueWith(async t =>
                {
                    if (await SaveCard.ImageOf(t.Result) is { } img) { pic.Children.Add(new Image { Source = img, Stretch = Stretch.UniformToFill }); if (smallBadge is not null) smallBadge.Visibility = Visibility.Visible; }
                    // a world without its own picture: its pack's icon, large, never a lot's picture
                    else if (packOf is not null) { var big = PackBadge(packOf, installed.FirstOrDefault(x => x.Pack == packOf).Dir, 72); big.HorizontalAlignment = HorizontalAlignment.Center; big.VerticalAlignment = VerticalAlignment.Center; pic.Children.Add(big); }
                    else pic.Children.Add(new LucideIcon { Kind = "globe", Size = 28, Stroke = Res("ApexIconMutedBrush"), StrokeWidth = 1.75 });
                }, TaskScheduler.FromCurrentSynchronizationContext());
                col.Children.Add(pic);
                var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10, Padding = new Thickness(14, 10, 14, 12) };
                var pack = w.Pack is { } sh ? Expansions.All.First(p => p.Short == sh) : null;
                if (pack is not null && smallBadge is not null) row.Children.Add(smallBadge);
                row.Children.Add(Col(Strong(w.Name), Muted(pack?.Name ?? label)));
                col.Children.Add(row);
                card.Child = col;
                wrap.Children.Add(card);
            }
            host.Children.Add(wrap);
        }
        host.Children.Add(Muted(T("Custom worlds go in Documents\\Electronic Arts\\The Sims 3\\InstalledWorlds. Removing one never touches saves made in it.")));
    }

    // ---------- Health ----------

    // one session, crash or freeze of the Stability page: what happened and what caused it and, opened, the clues each log gave
    UIElement TimelineRow(CrashTimeline.Entry e)
    {
        var c = LangCulture();
        var ok = e.End == CrashTimeline.Ending.Normal;
        var gb = (e.Peak / (double)(1L << 30)).ToString("0.0", c);
        string title, body = "", chip = "";
        string? tone = "Warning"; // (the chip's colour: Warning, Success, or none for a quiet one)
        switch (e.End)
        {
            case CrashTimeline.Ending.Normal: title = T("Closed normally"); break;
            case CrashTimeline.Ending.NoReport when e.Why == "driver":
            case CrashTimeline.Ending.Froze when e.Why == "driver":
                title = T("Froze when the graphics driver failed");
                body = T("The graphics driver reported a GPU error at that moment and the game stopped responding. Updating the driver, or turning off overlays while playing, usually helps.");
                chip = T("Graphics driver"); break;
            case CrashTimeline.Ending.Froze:
                title = T("Froze and was closed");
                body = T("The game stopped responding and was closed. No crash report names a file, so there is no way to tell what caused it.");
                chip = T("Froze"); tone = null; break;
            case CrashTimeline.Ending.NoReport:
                title = T("Closed without a crash report");
                body = T("The game stopped without writing a crash report: it froze and was closed, or the graphics driver stopped. No mod shows up as the cause.");
                chip = T("No report"); tone = null; break;
            default:
                (title, body, chip) = e.Why switch
                {
                    "driver" => (T("Crashed when the graphics driver failed"), T("The driver reported a GPU error at the same moment. Updating the graphics driver usually helps."), T("Graphics driver")),
                    "memory" => (T("Crashed with memory nearly full"), T("Memory reached {0} of the 4 GB the game can use. Fewer mods, less custom content or a smaller world help.", gb), T("Memory")),
                    "called" when e.Culprit is not null => (T("Crashed in a call from {0}", e.Culprit), T("{0} called {1}, and that call crashed.", e.Culprit, e.Into ?? ""), T("Mod")),
                    _ when e.Culprit is null => (T("Crashed in the game's own code"), T("No mod was calling that code."), T("The game")),
                    _ when e.Renderer => (T("Crashed in {0}", e.Culprit), T("In the renderer's own code, while the game was drawing."), T("Renderer")),
                    _ => (T("Crashed in {0}", e.Culprit), T("The crash was in its own code."), T("Mod")),
                };
                if (e.Culprit is null && e.Why is null) tone = null;
                if (e.Earlier)
                {
                    body = e.Replaced is { } r ? T("That version was replaced on {0}, and there was no crash in it since.", MonthDay(r)) : T("That version has been replaced, and there was no crash in it since.");
                    chip = T("Fixed by an update"); tone = "Success";
                }
                break;
        }
        if (e.Count > 1) title += " · " + T("{0} times", e.Count);

        // one line: the day and time, a dot (green closed well, amber crashed or froze, faint when an update fixed it, grey
        // closed without a report), what happened with its cause, and the details on demand
        var row = new Grid { ColumnSpacing = 16, Padding = new Thickness(20, 10, 16, 10), MinHeight = 66 };
        foreach (var w in new[] { new GridLength(104), GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto, GridLength.Auto }) row.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        var day = e.Count > 1 && e.First.Date != e.When.Date ? $"{MonthDay(e.First)} – {MonthDay(e.When)}" : Day(e.When);
        var time = e.Count > 1 ? T("{0} crashes", e.Count) : e.Played is { } p && p.TotalMinutes >= 1 ? $"{e.When.ToString("t", c)} · {T("{0} min", (int)p.TotalMinutes)}" : e.When.ToString("t", c);
        var when = new StackPanel { Spacing = 1, VerticalAlignment = VerticalAlignment.Center };
        when.Children.Add(new TextBlock { Text = day, FontSize = 14, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
        when.Children.Add(new TextBlock { Text = time, FontSize = 12, Foreground = Res("ApexMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
        row.Children.Add(when);
        var dot = e.End switch { CrashTimeline.Ending.Normal => "ApexSuccessBrush", CrashTimeline.Ending.NoReport => "ApexMutedBrush", _ => "ApexWarningBrush" };
        var mark = new Border { Width = 9, Height = 9, CornerRadius = new CornerRadius(5), Background = Res(dot), Opacity = e.Earlier ? 0.45 : 1, VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(mark, 1);
        row.Children.Add(mark);
        var what = new TextBlock { Text = title, FontSize = 14, FontWeight = ok ? FontWeights.Normal : FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center,
            Foreground = ok ? Res("ApexSoftTextBrush") : Res("TextFillColorPrimaryBrush") };
        Grid.SetColumn(what, 2);
        row.Children.Add(what);
        var right = ok ? (FrameworkElement)new TextBlock { Text = T("memory {0} of 4 GB", gb), FontSize = 12, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center } : Design.Parts.Chip(null, chip, tone: tone);
        Grid.SetColumn(right, 3);
        row.Children.Add(right);
        var all = new StackPanel();
        all.Children.Add(row);
        if (body.Length + e.Clues.Count == 0) return all;

        var inner = new StackPanel { Spacing = 10, Padding = new Thickness(155, 0, 18, 16), Visibility = Visibility.Collapsed };
        if (body.Length > 0) inner.Children.Add(new TextBlock { Text = body, FontSize = 13, Foreground = Res("ApexSoftTextBrush"), TextWrapping = TextWrapping.Wrap });
        if (e.Clues.Count > 0)
        {
            // the clues, one per line with the log it came from
            var clues = new StackPanel { Spacing = 6, Padding = new Thickness(14, 12, 14, 12), CornerRadius = new CornerRadius(8), Background = Res("ApexStripBrush"),
                BorderBrush = Res("ApexHairlineBrush"), BorderThickness = new Thickness(1) };
            string? lastSource = null;
            foreach (var cl in e.Clues)
            {
                var g = new Grid { ColumnSpacing = 10 };
                g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(140) });
                g.ColumnDefinitions.Add(new ColumnDefinition());
                // (the log's name once for its run of lines)
                g.Children.Add(new TextBlock { Text = cl.Source == lastSource ? "" : T(cl.Source), FontSize = 12, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap });
                var text = new TextBlock { Text = T(cl.Text, cl.Args), FontSize = 12, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true };
                Grid.SetColumn(text, 1);
                g.Children.Add(text);
                clues.Children.Add(g);
                lastSource = cl.Source;
            }
            inner.Children.Add(clues);
        }
        all.Children.Add(inner);
        var how = new Button { MinWidth = 88, VerticalAlignment = VerticalAlignment.Center };
        // (named with the row's title: a screen reader hears which one it opens)
        void Say(bool open)
        {
            how.Content = open ? T("Hide details") : T("Show details");
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(how, $"{how.Content}, {title}");
        }
        Say(false);
        how.Click += (_, _) =>
        {
            var show = inner.Visibility != Visibility.Visible;
            inner.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
            Say(show);
        };
        Grid.SetColumn(how, 4);
        row.Children.Add(how);
        return all;
    }

    // a finding's first sentence, and the rest ("" when it is one sentence)
    static (string Title, string Detail) Sentences(string text)
    {
        var i = text.IndexOfAny(['.', '。']);
        while (i >= 0 && i + 1 < text.Length && text[i] == '.' && text[i + 1] != ' ') i = text.IndexOfAny(['.', '。'], i + 1); // "d3d9.dll", "17.11"
        return i < 0 || i + 1 >= text.Length ? (text.TrimEnd('.', '。'), "") : (text[..i], text[(i + 1)..].Trim());
    }

    static string AreaIcon(HealthArea a) => a switch
    {
        HealthArea.ApexRadiance => "sparkles", HealthArea.Loaders => "plug", HealthArea.Graphics => "cpu", HealthArea.GameSettings => "sliders-horizontal",
        HealthArea.Mods => "puzzle", HealthArea.Stability => "activity", HealthArea.Saves => "save", _ => "hard-drive", // (the same as in the side pane)
    };

    Button? FindingAction(Health.Item it)
    {
        var f = it.Finding;
        // (the caches are chosen group by group, file by file, on their own page in Saves)
        if (f.Suggest == "Clear the game caches") return Button(T(f.Suggest), () => { Show(SavesScreen); SavesGo("caches"); });
        // a suggestion (clear the caches, back up a save): offered under its own name, never run by Fix or Repair
        if (f.CanApply && it.Area == HealthArea.Mods) return Button(T(f.Suggest!), async () =>
        {
            try { await ModWork(() => { f.Fix!(); return 0; }); _healthNote = (T("Applied"), null, null); }
            catch (Exception e) { App.Log(e); await Message(T("The launcher could not finish"), ErrorText(e)); }
            _modsLoaded = false;
            RefreshGame();
            BuildHealth();
        });
        if (f.CanApply) return Button(T(f.Suggest!), async () => { if (await Guarded(() => { Engine.CheckWritable(); f.Fix!(); }, T("Applied"), null, "Apply suggestion: {0}", args: f.Suggest!)) { _modsLoaded = false; RefreshGame(); BuildHealth(); } });
        if (f.CanFix) return Button(T("Fix"), async () => { if (await Guarded(() => { Engine.CheckWritable(); f.Fix!(); }, T("Fixed"), null, "Fix incompatible settings")) { RefreshGame(); BuildHealth(); } }, accent: true);
        if (ModsFor(it.Files) is { Count: > 0 } hits) return Button(T("Show in Mods"), () => ShowInMods(hits));
        if (f.Link is { } link) return Button(T("Read more"), () => Process.Start(new ProcessStartInfo(link) { UseShellExecute = true }));
        // (what is missing is installed in Components)
        if (f.Severity == Severity.Error && it.Area is (HealthArea.ApexRadiance or HealthArea.Loaders)) return Button(T("Components"), () => Show(ComponentsStep), accent: true);
        return null;
    }

    // the player's mods a finding names (by full path, game-relative path or file name)
    List<ModFile> ModsFor(IReadOnlyList<string> files) => files.Count == 0 ? [] : _mods.Where(m => files.Any(f =>
        f.Equals(m.Path, StringComparison.OrdinalIgnoreCase) || f.Replace('/', '\\').EndsWith(m.Rel, StringComparison.OrdinalIgnoreCase)
        || f.Equals(m.Name, StringComparison.OrdinalIgnoreCase))).ToList();

    // Mods, opened on those mods alone (a filter the player can take away) and chosen, whatever was searched or filtered there
    void ShowInMods(List<ModFile> hits)
    {
        CloseFind();
        CloseOrder();
        ClearFilters();
        ModSearch.Text = "";
        (_fOnly, _pickOnce) = (hits.Select(h => h.Rel).ToHashSet(StringComparer.OrdinalIgnoreCase), true);
        _modPlace = hits.All(h => h.FileType == "asi") ? AsiMods : AllMods;
        _folderSig = "";
        Show(ModsScreen);
    }

    void CopyReport()
    {
        var lines = new List<string> { App.Details(), "", "Health: " + _healthState };
        lines.AddRange(_healthAll.Select(i => $"[{i.Finding.Severity}{(IsIgnored(i) ? ", ignored" : "")}] {i.Area}: {string.Format(i.Finding.Text, i.Finding.Args)}"));
        var dp = new Windows.ApplicationModel.DataTransfer.DataPackage();
        dp.SetText(string.Join("\r\n", lines));
        Windows.ApplicationModel.DataTransfer.Clipboard.SetContent(dp);
    }

    // ---------- What's new ----------

    // What's new: one page, a card per project with its newest notes (the current one's layout), Apex Radiance and Sims 3
    // Modernization first, then the optional parts that are installed; the install steps each release repeats are left out
    void BuildNews()
    {
        var host = ScreenNews;
        host.Children.Clear();
        host.Children.Add(PageHead(T("What's new"), T("Release notes from each project's GitHub page.")));
        var s = _state;
        var shown = new List<(string Name, Release? Release, string? Installed)>
        {
            ("Apex Radiance", _latest.GetValueOrDefault(Releases.Apex), s?.ApexVersion),
            ("Sims 3 Modernization", ModRelease() ?? _latest.GetValueOrDefault(Releases.Modernization), Known(Components.Modernization)),
        };
        // (an optional part shows when it is installed: its notes concern the player then)
        if (s?.Loader is not null) shown.Add(("Ultimate ASI Loader", _latest.GetValueOrDefault(Releases.AsiLoader), s.Installed(Components.Loader)));
        if (s?.MonoPatcher == true) shown.Add(("MonoPatcher", _latest.GetValueOrDefault(Releases.MonoPatcher), s.Installed(Components.MonoPatcher)));
        if (s?.Layer == Layer.Dxvk) shown.Add(("DXVK", _latest.GetValueOrDefault(Releases.Dxvk), s.Installed(Components.Dxvk)));
        if (shown.All(x => x.Release is null))
        {
            host.Children.Add(Card(Muted(_offline ? T("No internet connection. The notes appear once the launcher can reach GitHub.") : T("Checking the latest versions…"))));
            return;
        }
        foreach (var (name, r, installed) in shown)
        {
            if (r is null) continue;
            host.Children.Add(Section(name));
            var notes = new StackPanel { Spacing = 8 };
            var head = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
            head.Children.Add(new TextBlock { Text = r.Version, FontSize = 20, FontWeight = FontWeights.SemiBold });
            var same = installed is { Length: > 0 } && installed.TrimStart('v', 'V') == r.Version.TrimStart('v', 'V');
            head.Children.Add(Pill(same ? T("Installed") : installed is not { Length: > 0 } ? T("Latest") : Newer(r.Version, installed) ? T("Newer than yours") : T("Latest"), same ? "ApexSuccessBrush" : "ApexAccentBrush"));
            notes.Children.Add(head);
            var lines = NotesLines(r.Body ?? T("The notes didn't load. You can read them on GitHub."), r.Version).ToList();
            // (long notes show about their first screen; the rest opens in place)
            const int Budget = 1400;
            var more = new StackPanel { Spacing = 8, Visibility = Visibility.Collapsed };
            var used = 0;
            foreach (var l in lines)
            {
                (used < Budget ? notes : more).Children.Add(l);
                used += (l as TextBlock ?? (l as Grid)?.Children[1] as TextBlock)?.Text.Length ?? 0;
            }
            var links = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 20, Margin = new Thickness(0, 8, 0, 0) };
            if (more.Children.Count > 0)
            {
                notes.Children.Add(more);
                var toggle = new HyperlinkButton { Content = T("Show all"), Padding = new Thickness(0) };
                toggle.Click += (_, _) => { var open = more.Visibility != Visibility.Visible; more.Visibility = open ? Visibility.Visible : Visibility.Collapsed; toggle.Content = open ? T("Show less") : T("Show all"); };
                links.Children.Add(toggle);
            }
            var repo = r.Repo;
            var tag = r.Tag;
            links.Children.Add(Link(T("Open on GitHub"), () => Process.Start(new ProcessStartInfo($"https://github.com/{repo}/releases/tag/{Uri.EscapeDataString(tag)}") { UseShellExecute = true })));
            notes.Children.Add(links);
            host.Children.Add(Card(notes));
        }
    }

    // a release body's lines as the page shows them: headings, bullets and paragraphs, without the install or download steps,
    // tables and pictures
    IEnumerable<FrameworkElement> NotesLines(string body, string? version = null)
    {
        var skip = false;
        foreach (var raw in body.Replace("\r", "").Split('\n'))
        {
            var line = System.Net.WebUtility.HtmlDecode(raw).TrimEnd(); // (&nbsp; and the like, as GitHub shows them)
            if (line.Length == 0) continue;
            if (line.StartsWith('#'))
            {
                var title = line.TrimStart('#', ' ');
                // (a heading that only repeats the version shown above it)
                if (version is not null && title.TrimStart('v', 'V').StartsWith(version.TrimStart('v', 'V'), StringComparison.OrdinalIgnoreCase)) continue;
                skip = System.Text.RegularExpressions.Regex.IsMatch(title, @"\b(install|installation|download|downloads)\b", System.Text.RegularExpressions.RegexOptions.IgnoreCase);
                if (!skip) yield return new TextBlock { Text = Plain(title), FontSize = 16, FontWeight = FontWeights.SemiBold, Margin = new Thickness(0, 8, 0, 0), TextWrapping = TextWrapping.Wrap };
                continue;
            }
            if (skip || line.Trim().Trim('-', '*', '_').Length == 0 || line.TrimStart().StartsWith('|') || line.TrimStart().StartsWith("![") || line.TrimStart().StartsWith("<")) continue;
            var t = line.TrimStart();
            if (t.StartsWith("- ") || t.StartsWith("* "))
            {
                // (the lines of a long one start under its text, not under the dot)
                var item = new Grid { ColumnSpacing = 8 };
                item.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                item.ColumnDefinitions.Add(new ColumnDefinition());
                var text = Body(Plain(t[2..]));
                Grid.SetColumn(text, 1);
                item.Children.Add(Body("•"));
                item.Children.Add(text);
                yield return item;
                continue;
            }
            var line1 = Body(Plain(t));
            if (t.StartsWith("**") && t.EndsWith("**") && t.Length > 4) (line1.FontWeight, line1.Foreground) = (FontWeights.SemiBold, Res("TextFillColorPrimaryBrush"));
            yield return line1;
        }
    }

    static string Plain(string md) => System.Text.RegularExpressions.Regex.Replace(md.Replace("**", "").Replace("`", ""), @"\[([^\]]+)\]\([^)]+\)", "$1"); // ([text](link) reads as text)
    static string? FirstLine(string? md) => md?.Replace("\r", "").Split('\n').Select(l => l.Trim()).FirstOrDefault(l => l.Length > 0 && !l.StartsWith('#')) is { } l ? Plain(l) : null;

    // ---------- Settings ----------

    // Settings' Backups: everything the launcher keeps aside, to another folder
    async Task MoveBackupsRoot()
    {
        if (_busy || _running) { await Message(T("The launcher is applying changes"), T("Wait until it finishes, then try again.")); return; }
        if (await new Microsoft.Windows.Storage.Pickers.FolderPicker(AppWindow.Id).PickSingleFolderAsync() is not { } f) return;
        var games = _games.Select(x => Scan.DocumentsFor(x.Game)).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        try
        {
            // (held like mod work: closing the window or a newer copy must not cut the move in half)
            var left = await ModWork(() => Backups.MoveRoot(Backups.Target(f.Path), games));
            _settings.BackupsDir = LauncherSettings.Load().BackupsDir; // (Settings saves its own copy later)
            ModMerge.ForgetAll(); // (the merges' records and the mods list name the old folder)
            _modsLoaded = false;
            _savesSig = ""; // (and so do the backups the Saves screen has read)
            if (left.Count > 0) await Message(T("Some files stayed in the old folder"), T("{0} files are in use or already there. They are still in {1}.", left.Count, Path.GetDirectoryName(left[0]) ?? ""));
        }
        catch (Exception e) { App.Log(e); await Message(T("The backups were not moved"), ErrorText(e)); }
        BuildSettings();
    }

    void BuildSettings()
    {
        var host = ScreenSettings;
        host.Children.Clear();
        host.Children.Add(PageHead(T("Settings"), null));
        host.Children.Add(Section(T("Starting the game")));
        var installed = Environment.ProcessPath is { } exe && LauncherInstall.IsInstalledCopy(exe);
        host.Children.Add(Toggle("eye-off", T("Hide while playing"), T("The launcher comes back when the game closes"), _settings.HideWhilePlaying,
            on => { _settings.HideWhilePlaying = on; _settings.Save(); }));
        host.Children.Add(Toggle("shield-check", T("Apply safe fixes without asking"), T("You can undo them in Repair or remove"), _settings.FixWithoutAsking,
            on => { _settings.FixWithoutAsking = on; _settings.Save(); }));
        host.Children.Add(Section(T("Updates")));
        host.Children.Add(Toggle("wand-sparkles", T("Install updates when I press Play"), T("The game starts once they are installed"), _settings.InstallUpdatesOnPlay,
            on => { _settings.InstallUpdatesOnPlay = on; _settings.Save(); }));
        host.Children.Add(Toggle("flask-conical", T("Beta versions of Apex Radiance"), T("Get new versions early. They may have bugs."), _settings.ApexBeta,
            on => _ = SetApexChannel(on)));
        // (the channel's version comes in when the player applies it: said here, where the channel was chosen)
        if (!_loading && _state is { ApexVersion: { } have } st && ApexChanges(st) && Latest(Components.Apex) is { } offer)
            host.Children.Add(Row("refresh-cw", "Apex Radiance " + (have == "?" ? offer : have + " \u2192 " + offer), T("Apply this change in Components"), Button(T("Open Components"), () => Show(ComponentsStep))));
        host.Children.Add(Section(T("Appearance")));
        host.Children.Add(ThemeCard());
        string[] modes = ["system", "dark", "light"];
        var mode = new ComboBox { Width = 232 };
        foreach (var label in new[] { T("Same as Windows"), T("Dark"), T("Light") }) mode.Items.Add(label);
        mode.SelectedIndex = Math.Max(0, Array.IndexOf(modes, _settings.Mode));
        mode.SelectionChanged += (_, _) =>
        {
            _settings.Mode = modes[Math.Max(0, mode.SelectedIndex)];
            _settings.Save();
            _settingsFocus = "mode";
            ApplyMode();
            DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () => _settingsFocus = null); // (no rebuild came: the same light or dark)
        };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(mode, T("Light or dark"));
        host.Children.Add(Row("contrast", T("Light or dark"), T("Can be different from Windows"), mode));
        var picture = new ComboBox { Width = 232 };
        string[] kinds = ["gallery", "household", "none"];
        foreach (var k in kinds) picture.Items.Add(k switch { "gallery" => T("A picture from the gallery"), "household" => T("The household's photo"), _ => T("No picture") });
        picture.SelectedIndex = Math.Max(0, Array.IndexOf(kinds, _settings.HomePicture));
        picture.SelectionChanged += (_, _) => { _settings.HomePicture = kinds[Math.Max(0, picture.SelectedIndex)]; _settings.Save(); };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(picture, T("Picture at the top of Home"));
        host.Children.Add(Row("image", T("Picture at the top of Home"), T("Choose where it comes from"), picture));
        var chosen = (_gal ??= LoadGallery()).HomePicture is { } hp && File.Exists(hp);
        var choose = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        choose.Children.Add(Button(T("Choose in the gallery"), () => Show(GalleryScreen)));
        if (chosen) choose.Children.Add(Button(T("Use the newest"), () => { _gal!.HomePicture = null; Gallery.Save(_gal); BuildSettings(); }));
        host.Children.Add(Row("image-plus", T("Gallery picture"), chosen ? T("The one you chose in the gallery") : T("The newest one you took"), choose));
        var strength = new Slider { Minimum = 30, Maximum = 100, StepFrequency = 5, Width = 232, Value = Math.Clamp(_settings.HomePictureStrength, 30, 100) };
        strength.ValueChanged += (_, e) => { _settings.HomePictureStrength = (int)e.NewValue; _settings.Save(); };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(strength, T("Picture strength"));
        host.Children.Add(Row("sliders-horizontal", T("Picture strength"), T("Lower it for a quieter picture"), strength));
        string[] backs = ["mica", "micaalt", "acrylic", "solid"];
        var back = new ComboBox { Width = 232 };
        foreach (var label in new[] { T("Mica (Windows default)"), T("Mica, stronger"), T("Acrylic"), T("Solid colour") }) back.Items.Add(label);
        back.SelectedIndex = Math.Max(0, Array.IndexOf(backs, _settings.Backdrop));
        back.SelectionChanged += (_, _) => { _settings.Backdrop = backs[Math.Max(0, back.SelectedIndex)]; _settings.Save(); ApplyBackdrop(); };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(back, T("Window background"));
        host.Children.Add(Row("layers", T("Window background"), T("Mica and Acrylic take a tint from your wallpaper"), back));
        host.Children.Add(Section(T("General")));
        host.Children.Add(Toggle("power", T("Start with Windows"), T("Opens quietly in the notification area"), LauncherInstall.RunsAtStartup(),
            on => LauncherInstall.SetRunAtStartup(Paths.InstalledExe, on), enabled: installed));
        host.Children.Add(Toggle("puzzle", T("Open mod files with Apex Launcher"), T(".package and .sims3pack files may take its icon"), _settings.OpenModFiles,
            on => { _settings.OpenModFiles = on; _settings.Save(); LauncherInstall.SetOpenWith(Paths.InstalledExe, on); }, enabled: installed));
        Button? change = null;
        change = Button(T("Change"), () => OnLanguage(change!, new RoutedEventArgs()));
        host.Children.Add(Row("languages", T("Language"), Languages.First(l => l.Code == Lang).Name, change));
        host.Children.Add(Row("folder", T("Game folder"), _game?.Root ?? T("No game chosen"), Id(Button(T("Change"), () => Show(GameStep)), "SettingsGame")));
        var backups = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2,
            Children = { Button(T("Open"), () => OpenFolder(Backups.Root)), Id(Button(T("Change"), () => Safe(MoveBackupsRoot())), "SettingsBackups") } };
        host.Children.Add(Row("archive", T("Backups"), Backups.Root, backups));
        host.Children.Add(Row("file-down", T("Logs"), T("Attach them when you ask for help"), Button(T("Open log folder"), () => OpenFolder(App.LogDir))));
        host.Children.Add(Row("wrench", T("Repair or remove"), T("Repair the game, remove a component or go back to a restore point"), Id(Button(T("Open"), () => Show(Manage)), "SettingsManage")));
        host.Children.Add(InstallModeRow());
        host.Children.Add(Row("info", T("Credits and licences"), T("Apex Launcher {0}", App.Version), Id(Button(T("Open"), () => Show(About)), "SettingsAbout")));
        host.Children.Add(Row("trash-2", T("Uninstall Apex Launcher"), T("Removes everything it installed but keeps your saves and mods"),
            Id(Button(T("Uninstall"), async () => await UninstallAsync(), danger: true), "SettingsUninstall")));
        // (a theme or light and dark rebuilt the page: the keyboard stays on what was chosen)
        if ((_settingsFocus switch { "mode" => (Control)mode, "theme" => _themeInUse, _ => null }) is Control again) FocusOnLoad(again);
        _settingsFocus = null;
    }

    string? _settingsFocus; // (what Settings focuses again once rebuilt: "theme" or "mode")
    Button? _themeInUse;

    static void FocusOnLoad(Control c)
    {
        void Go(object s, RoutedEventArgs e) { c.Loaded -= Go; c.Focus(FocusState.Programmatic); }
        c.Loaded += Go;
    }

    // the colour themes, each as its own gradient; the one in use has a ring
    Border ThemeCard()
    {
        var grid = new CardGrid { MinItemWidth = 104, Spacing = Design.Space.X4, Even = true };
        foreach (var t in Design.Theme.All.Append(Design.Theme.Of(Design.Theme.Windows)))
        {
            var on = t.Id == Design.DesignSystem.Theme.Id;
            // (the colour in a ring: the theme in use ringed in the text's colour, one under the pointer in a quiet line; the
            // ring and the colour share one rounding, so the tile is the same shape at every corner)
            var colour = new Border { Height = 52, CornerRadius = new CornerRadius(Design.Radius.Control), Background = Design.DesignSystem.Swatch(t) };
            if (on)
            {
                var tick = Lucide.Icon("check", 18, new Microsoft.UI.Xaml.Media.SolidColorBrush(t.Gradient().Ink), 2.5);
                (tick.HorizontalAlignment, tick.VerticalAlignment) = (HorizontalAlignment.Center, VerticalAlignment.Center);
                colour.Child = tick;
            }
            var ring = new Border { Child = colour, Padding = new Thickness(3), BorderThickness = new Thickness(2), CornerRadius = new CornerRadius(Design.Radius.Control + 5),
                BorderBrush = on ? Res("TextFillColorPrimaryBrush") : Res("ApexClearBrush") };
            var b = new Button
            {
                Padding = new Thickness(0), BorderThickness = new Thickness(0), Background = Res("ApexClearBrush"), CornerRadius = new CornerRadius(Design.Radius.Control + 5),
                HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Content = new StackPanel { Spacing = Design.Space.X2, Children = { ring, new TextBlock { Text = T(t.Name), FontSize = 13, HorizontalAlignment = HorizontalAlignment.Center, FontWeight = on ? FontWeights.SemiBold : FontWeights.Normal,
                    Foreground = on ? Res("TextFillColorPrimaryBrush") : Res("ApexMutedBrush") } } },
            };
            foreach (var key in new[] { "ButtonBackgroundPointerOver", "ButtonBackgroundPressed" }) b.Resources[key] = Res("ApexClearBrush");
            if (!on)
            {
                b.PointerEntered += (_, _) => ring.BorderBrush = Res("ApexInputBorderHoverBrush");
                b.PointerExited += (_, _) => ring.BorderBrush = Res("ApexClearBrush");
            }
            HandCursor.On(b);
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, T(t.Name) + (on ? ", " + T("in use") : ""));
            b.Click += (_, _) => { _settings.Theme = t.Id; _settings.Save(); Design.DesignSystem.Apply(t.Id); _settingsFocus = "theme"; ThemeChanged(); };
            if (on) _themeInUse = b;
            grid.Children.Add(b);
        }
        var words = new StackPanel { Spacing = 2, VerticalAlignment = VerticalAlignment.Center, Children = { new TextBlock { Text = T("Theme"), FontSize = 14, FontWeight = FontWeights.SemiBold }, Muted(T("The colours of the launcher")) } };
        var head = new Grid { ColumnSpacing = Design.Space.IconToText };
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        head.ColumnDefinitions.Add(new ColumnDefinition());
        head.Children.Add(RowIcon("palette"));
        Grid.SetColumn(words, 1);
        head.Children.Add(words);
        var card = new Border { Padding = new Thickness(Design.Space.CardPad), Child = new StackPanel { Spacing = Design.Space.CardPad, Children = { head, grid } } };
        Soft(card);
        return Join(card);
    }

    // ---------- uninstall ----------

    // Settings' Uninstall and Windows' Installed apps (--uninstall)
    public async Task UninstallAsync(bool fromWindows = false)
    {
        if (Games.IsRunning()) { await Message(T("Close the game first"), T("The Sims 3 is open, and the uninstall changes its files.")); return; }
        var keep = new CheckBox { Content = T("Keep my settings, albums and mod notes"), IsChecked = true };
        var text = new StackPanel { Spacing = 16, Width = Design.Dialogs.Small };
        text.Children.Add(Body(T("Apex Radiance and every component the launcher installed are removed, and every file they replaced is put back. Mods you turned off are turned on again. Your saves and your own mods stay.")));
        text.Children.Add(keep);
        var ok = await ShowDialog(new ContentDialog { Tag = "!trash-2", Title = T("Uninstall Apex Launcher"), Content = text, PrimaryButtonText = T("Uninstall"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.None, XamlRoot = Content.XamlRoot, PrimaryButtonStyle = DangerButton }) == ContentDialogResult.Primary;
        if (!ok) { if (fromWindows) Application.Current.Exit(); return; }
        _busy = true;
        var keepSettings = keep.IsChecked == true;
        // (from Installed apps a launcher can still be open, in the tray too: it closes first, or its exe and folder stay)
        // (one busy with a restore or a clean does not close: uninstalling under it would leave that change half done)
        if (fromWindows && !await Task.Run(CloseOtherCopies))
        {
            _busy = false;
            await Message(T("Apex Launcher is still open"), T("Another Apex Launcher window didn't close. Let it finish what it is doing or close it, then uninstall again."));
            Application.Current.Exit();
            return;
        }
        var left = new List<string>();
        try
        {
            var games = await Task.Run(Uninstall.Games);
            // (frame generation the launcher turned on is machine-wide: turning it off needs administrator too)
            var needAdmin = !Elevation.IsElevated && (games.Any(g => !Elevation.CanWrite(g.Bin)) || SmoothMotion.SetupTurnedOn || Afmf.SetupTurnedOn);
            if (needAdmin && Environment.ProcessPath is { } exe)
            {
                var p = Elevation.StartMaintenance(exe, "*", "uninstall");
                if (p is null) { _busy = false; await Message(T("Nothing was changed"), T("Windows did not get your permission. Try again and choose Yes when it asks.")); return; }
                await p.WaitForExitAsync();
                if (p.ExitCode != 0) left.Add(T("some files that could not be restored (the log has the details)"));
            }
            left.AddRange(await Task.Run(() =>
            {
                var stayed = new List<string>();
                foreach (var g in games)
                {
                    try { if (!needAdmin) stayed.AddRange(Uninstall.FromGame(g, Scan.DocumentsFor(g))); }
                    catch (Exception e) { App.Log(e); stayed.Add(g.Root + ": " + ErrorText(e)); }
                    // (the player's own folders, as the player, whatever happened in the game folder)
                    try { stayed.AddRange(Uninstall.FromDocuments(g, Scan.DocumentsFor(g), keepSettings)); }
                    catch (Exception e) { App.Log(e); stayed.Add(Scan.DocumentsFor(g) + ": " + ErrorText(e)); }
                }
                if (!needAdmin)
                {
                    // (frame generation the drivers did not turn off: the uninstall is not done, and its record stays)
                    var (nv, amd) = Uninstall.MachineData();
                    if (nv is not null) { App.Log(new InvalidOperationException("Smooth Motion off: " + nv)); stayed.Add(T("Turn off {0}", "NVIDIA Smooth Motion") + ": " + T(Engine.FriendlyFrameGenError(nv, false, false))); }
                    if (amd is not null) { App.Log(new InvalidOperationException("AFMF off: " + amd)); stayed.Add(T("Turn off {0}", "AMD Fluid Motion Frames") + ": " + T(Engine.FriendlyFrameGenError(amd, true, false))); }
                }
                return stayed;
            }));
        }
        catch (Exception e) { App.Log(e); left.Add(ErrorText(e)); }
        _busy = false;
        if (left.Count > 0)
        {
            // (the launcher stays: without it nothing could finish the job or put the rest back)
            await Message(T("The uninstall did not finish"), T("These are still on this PC:") + "\n\n" + string.Join("\n", left) + "\n\n" + T("Apex Launcher stays installed so you can try again."));
            if (fromWindows) Application.Current.Exit();
            return;
        }
        // the launcher's own removal comes after the message: its delayed delete of the exe and folders waits a few seconds,
        // less than a player takes to read it (and it still runs when the window is closed instead of OK)
        var gone = false;
        void RemoveLauncher() { if (gone) return; gone = true; Uninstall.Launcher(keepData: keepSettings); }
        AppWindow.Closing += (_, _) => RemoveLauncher();
        await Message(T("Apex Launcher was uninstalled"), T("Everything it installed was removed, and the files it replaced are back."));
        RemoveLauncher();
        Application.Current.Exit();
    }

    // true when none is left open
    static bool CloseOtherCopies()
    {
        try { if (EventWaitHandle.TryOpenExisting(@"Local\ApexLauncher.Replace", out var close)) using (close) close.Set(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
        // (only this Windows session's: the event reaches no other, and another user's copy runs from that user's own install)
        var session = System.Diagnostics.Process.GetCurrentProcess().SessionId;
        List<System.Diagnostics.Process> Others() => [.. System.Diagnostics.Process.GetProcessesByName("ApexLauncher").Where(p => p.Id != Environment.ProcessId && p.SessionId == session)];
        foreach (var p in Others())
            try { using (p) p.WaitForExit(10000); } catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception) { }
        var left = Others();
        foreach (var p in left) p.Dispose();
        return left.Count == 0;
    }

    // What Play puts in first, each with its versions and the first line of its notes: update and play, play as it is, or
    // nothing (true, false, null)
    // Play with updates waiting: each one in a row (its icon, what it is, the version it goes from and to), and the choice of
    // updating first, playing as it is or staying
    // Play's question when the game's files have safe fixes: true fixes them first, false plays as is, null is Cancel
    async Task<bool?> FixesFirst(List<Health.Item> fixable)
    {
        var body = new StackPanel { Spacing = Design.Space.X4, Width = Design.Dialogs.Medium };
        body.Children.Add(Design.Dialogs.Words(T("Apex Launcher can fix these before the game starts. Each file keeps a copy you can put back in Repair or remove.")));
        var list = new StackPanel { Spacing = Design.Space.X2 };
        foreach (var i in fixable) list.Children.Add(Design.Dialogs.Words("• " + T(i.Finding.Text, i.Finding.Args)));
        body.Children.Add(list);
        var r = await ShowDialog(new ContentDialog
        {
            Tag = "wrench", Title = T("Fix the game's files first?"), Content = body,
            PrimaryButtonText = T("Fix and play"), SecondaryButtonText = T("Play without fixing"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
        });
        return r == ContentDialogResult.Primary ? true : r == ContentDialogResult.Secondary ? false : null;
    }

    async Task<bool?> UpdatesFirst(List<string> ups)
    {
        var body = new StackPanel { Spacing = Design.Space.X4, Width = Design.Dialogs.Medium };
        body.Children.Add(Design.Dialogs.Words(T("The game starts once they are installed. Your settings stay.")));
        var list = new StackPanel();
        foreach (var c in ups)
        {
            var from = InstalledOf(c);
            var to = ReleaseOf(c)?.Version;
            var g = new Grid { ColumnSpacing = Design.Space.IconToText, MinHeight = 64, Padding = new Thickness(16, 12, 16, 12), BorderBrush = Res("ApexCardBorderBrush"), BorderThickness = new Thickness(0, list.Children.Count == 0 ? 0 : 1, 0, 0) };
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            g.ColumnDefinitions.Add(new ColumnDefinition());
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            FrameworkElement icon = c == Components.Apex
                ? new Image { Source = new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri("ms-appx:///Assets/apex_logo.png")), Width = 40, Height = 40 }
                : Design.IconTile.Of(c == Components.Modernization ? "wrench" : c is Components.Bridge or Components.Dxvk ? "monitor" : c == Components.RestartHost ? "rotate-ccw" : "package");
            icon.VerticalAlignment = VerticalAlignment.Center;
            g.Children.Add(icon);
            // (what the component does, as Components says it; the release's own title only for one with no line of its own)
            var what = c switch
            {
                Components.Apex => T("Lighting, picture and performance for The Sims 3"),
                Components.Modernization => T("Fixes stutters, Sims getting stuck and crashes"),
                Components.Bridge => T("About 600 MB more memory for big worlds"),
                Components.Dxvk => T("Vulkan, fewer stutters"),
                Components.RestartHost => T("Opens your last save again with free memory when the game is running out"),
                _ => Paragraphs(ReleaseOf(c)?.Body).FirstOrDefault() ?? "",
            };
            var words = new StackPanel { Spacing = 2, VerticalAlignment = VerticalAlignment.Center };
            words.Children.Add(new TextBlock { Text = Name(c), FontSize = 14, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
            if (what.Length > 0) words.Children.Add(new TextBlock { Text = what, FontSize = 13, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap, MaxLines = 2, TextTrimming = TextTrimming.CharacterEllipsis });
            Grid.SetColumn(words, 1);
            g.Children.Add(words);
            // (the versions on the right: the one installed faint, the new one plain)
            if (to is not null)
            {
                var versions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X1, VerticalAlignment = VerticalAlignment.Center };
                if (from is { Length: > 0 } && from != "?")
                {
                    versions.Children.Add(new TextBlock { Text = from, FontSize = 13, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center });
                    versions.Children.Add(Lucide.Icon("arrow-right", 14, Res("ApexMutedBrush")));
                }
                versions.Children.Add(Design.Parts.Chip(null, to, tone: "Accent"));
                Grid.SetColumn(versions, 2);
                g.Children.Add(versions);
            }
            list.Children.Add(g);
        }
        body.Children.Add(new Border { Child = list, CornerRadius = new CornerRadius(Design.Radius.Card), BorderThickness = new Thickness(1), BorderBrush = Res("ApexCardBorderBrush"), Background = Res("ApexRaisedBrush") });
        var r = await ShowDialog(new ContentDialog
        {
            Tag = "download", Title = ups.Count == 1 ? T("1 update installs first") : T("{0} updates install first", ups.Count), Content = body,
            PrimaryButtonText = T("Update and play"), SecondaryButtonText = T("Play without updating"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
        });
        return r == ContentDialogResult.Primary ? true : r == ContentDialogResult.Secondary ? false : null;
    }

    // Start with Windows: only the notification area icon until the player opens the window
    public void StartInTray() => TrayShow(T("Apex Launcher"));

    // a newer copy was installed while this one runs: this one closes so the new one opens in its place (never in the
    // middle of a change: the new one then shows this window and closes)
    // mod work (merge, split, take out, edit) off the UI thread, with the window and Quit held until it ends
    async Task<TR> ModWork<TR>(Func<TR> work)
    {
        while (_busy) await Task.Delay(100); // (one at a time: the first to end would clear the mark of the other)
        _busy = true;
        try { return await Task.Run(work); }
        finally { _busy = false; }
    }

    public bool QuitForNewerCopy()
    {
        if (_busy || _savesBusy) return false;
        _tray?.Dispose();
        Application.Current.Exit();
        return true;
    }

    // Installed apps' Uninstall: the window opens on the uninstall question
    public void UninstallWhenShown() => ((FrameworkElement)Content).Loaded += async (_, _) => await UninstallAsync(fromWindows: true);

    // the administrator copy's uninstall (no window): every game, then the machine-wide markers
    // (the Documents part runs afterwards in the player's copy)
    public static int UninstallElevated()
    {
        var failed = false;
        foreach (var g in Uninstall.Games())
        {
            try { if (Uninstall.FromGame(g, Scan.DocumentsFor(g)).Count > 0) failed = true; }
            catch (Exception e) { App.Log(e); failed = true; }
        }
        var (nv, amd) = Uninstall.MachineData();
        if (nv is not null) { App.Log(new InvalidOperationException("Smooth Motion off: " + nv)); failed = true; }
        if (amd is not null) { App.Log(new InvalidOperationException("AFMF off: " + amd)); failed = true; }
        return failed ? 1 : 0;
    }

    // ---------- small builders ----------

    // a tab of a bar under a title: the first one without the bar's inner left space, so its text starts on the title's edge
    static SelectorBarItem Tab(string text, bool first)
    {
        var t = new SelectorBarItem { Text = text };
        if (first) t.Margin = new Thickness(-12, 0, 0, 0);
        return t;
    }

    static TextBlock Heading(string t) => new() { Text = t, Style = (Style)Application.Current.Resources["ApexTitle"] };
    static TextBlock Strong(string t) => new() { Text = t, FontSize = 16, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
    static TextBlock Body(string t) => Design.Dialogs.Words(t);
    static TextBlock Muted(string t) => new() { Text = t, Style = (Style)Application.Current.Resources["ApexMuted"] };
    static TextBlock Eyebrow(string t) => new() { Text = t, FontSize = 12, FontWeight = FontWeights.SemiBold, Foreground = Res("ApexMutedBrush") };

    // every page opens the same: its title, one line under it, and what acts on the whole page on the right
    static Grid PageHead(string title, string? sub = null, FrameworkElement? act = null)
    {
        var g = new Grid { ColumnSpacing = 16 };
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var name = Heading(title);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetHeadingLevel(name, Microsoft.UI.Xaml.Automation.Peers.AutomationHeadingLevel.Level1);
        var words = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center, Children = { name } };
        if (sub is not null) words.Children.Add(PageSub(sub));
        g.Children.Add(words);
        if (act is not null) { Grid.SetColumn(act, 1); act.VerticalAlignment = VerticalAlignment.Center; g.Children.Add(act); }
        return g;
    }
    // the way back from a page of a screen, over its title (the chevron stands on the title's edge)
    static Button BackButtonTo(string name, Action go, string id)
    {
        var back = Design.Parts.Back(name, T("Back to {0}", name), go);
        back.Margin = new Thickness(0, 0, 0, Design.Space.X4);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetAutomationId(back, id);
        return back;
    }
    static TextBlock PageSub(string t) { var s = Muted(t); (s.FontSize, s.LineHeight) = (14, 20); return s; }

    // a section's title, with what acts on the section on the right
    static Grid Section(string t, FrameworkElement? end = null)
    {
        var g = new Grid { MinHeight = 24, Margin = new Thickness(0, 28, 0, 8) };
        var title = new TextBlock { Text = t, FontSize = 16, FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetHeadingLevel(title, Microsoft.UI.Xaml.Automation.Peers.AutomationHeadingLevel.Level2);
        g.Children.Add(title);
        if (end is not null) { end.HorizontalAlignment = HorizontalAlignment.Right; end.VerticalAlignment = VerticalAlignment.Center; g.Children.Add(end); }
        return g;
    }

    // the icon at the start of a row
    static Border RowIcon(string icon) => Design.IconTile.Of(icon);

    // a field to search in: a card's fill and one even line around it, in the height of the buttons beside it
    static TextBox Field(TextBox b)
    {
        b.Padding = new Thickness(12, 8, 8, 8);
        return b;
    }

    // a field to search in with its glass, as the Mods page draws both of its own: the line turns to the accent with the keyboard in it
    static Border SearchField(TextBox b)
    {
        var none = Res("ApexClearBrush");
        (b.Background, b.BorderThickness, b.Padding, b.MinWidth, b.MinHeight, b.VerticalAlignment) = (none, new Thickness(0), new Thickness(0, 5, 0, 6), 0, 32, VerticalAlignment.Center);
        foreach (var k in new[] { "TextControlBackgroundFocused", "TextControlBackgroundPointerOver", "TextControlBorderBrushFocused", "TextControlBorderBrushPointerOver" }) b.Resources[k] = none;
        b.Resources["TextControlBorderThemeThicknessFocused"] = new Thickness(0);
        var g = new Grid { ColumnSpacing = 12 };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.Children.Add(Lucide.Icon("search", 16, Res("ApexMutedBrush")));
        Grid.SetColumn(b, 1);
        g.Children.Add(b);
        var box = new Border { Child = g, Height = Design.Size.Control, CornerRadius = new CornerRadius(Design.Radius.Control), BorderThickness = new Thickness(1), BorderBrush = Res("ApexInputBorderBrush"), Background = Res("ApexCardBrush"), Padding = new Thickness(11, 0, 4, 0) };
        b.GotFocus += (_, _) => box.BorderBrush = Res("ApexAccentBrush");
        b.LostFocus += (_, _) => box.BorderBrush = Res("ApexInputBorderBrush");
        return box;
    }

    // a place with nothing in it yet
    static FrameworkElement EmptyPlace(string icon, string text)
    {
        var mark = Lucide.Icon(icon, 32, Res("ApexIconMutedBrush"), 1.6);
        mark.HorizontalAlignment = HorizontalAlignment.Center;
        var words = PageSub(text);
        (words.TextAlignment, words.MaxWidth) = (TextAlignment.Center, 320);
        return new StackPanel { Spacing = 12, Margin = new Thickness(0, 64, 0, 64), HorizontalAlignment = HorizontalAlignment.Center, Children = { mark, words } };
    }

    static UIElement Col(params UIElement[] items) { var s = new StackPanel { Spacing = 4 }; foreach (var i in items) s.Children.Add(i); return s; }
    static Border Card(UIElement child, bool pad = true) => new() { Style = (Style)Application.Current.Resources["ApexCard"], Child = child, Padding = new Thickness(pad ? Design.Space.CardPad : 0) };
    static Border Card(UIElement a, UIElement b) => Card(Col(a, b));

    static StackPanel Icon(string glyph, string text)
    {
        var s = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        s.Children.Add(new LucideIcon { Kind = glyph, Size = 14, Follow = true, StrokeWidth = 1.75 });
        s.Children.Add(new TextBlock { Text = text });
        return s;
    }

    static Button Button(string text, Action click, bool accent = false, bool danger = false)
    {
        var b = new Button { Content = text, MinHeight = 36, Padding = new Thickness(14, 0, 14, 0) };
        if (accent) b.Style = (Style)Application.Current.Resources["AccentButtonStyle"];
        if (danger) b.Foreground = Res("ApexErrorBrush");
        b.Click += (_, _) => click();
        return b;
    }

    static Button Button(string text, Func<Task> click, bool accent = false, bool danger = false)
    {
        var b = Button(text, () => { }, accent, danger);
        b.Click += async (_, _) => await click();
        return b;
    }

    // an automation id for UI tests (ui-smoke finds Settings' row buttons by it)
    static Button Id(Button b, string id) { Microsoft.UI.Xaml.Automation.AutomationProperties.SetAutomationId(b, id); return b; }

    static HyperlinkButton Link(string text, Action click)
    {
        var l = new HyperlinkButton { Content = text, Padding = new Thickness(0) };
        l.Click += (_, _) => click();
        return l;
    }

    static Border Pill(string text, string brush) => new()
    {
        Style = (Style)Application.Current.Resources["ApexPill"],
        Child = new TextBlock { Text = text, FontSize = 11, Foreground = Res(brush) },
    };

    // closed: what a closable banner runs when its own close button is pressed
    InfoBar Banner(InfoBarSeverity sev, string title, string text, string? action = null, Action? run = null, Action? closed = null)
    {
        var bar = new InfoBar { IsClosable = closed is not null };
        if (closed is not null) bar.CloseButtonClick += (_, _) => closed();
        SetInfo(bar, sev, title, text, action, run);
        return bar;
    }

    // a row of Settings, as Components and Game settings draw theirs: icon, name and what it does, the control on the right
    // (more: a link under the line, such as what opens the row's own list)
    static Border Row(string? icon, string title, string detail, UIElement? action, UIElement? more = null)
    {
        var g = new Grid { ColumnSpacing = 16, VerticalAlignment = VerticalAlignment.Center };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        if (icon is not null) g.Children.Add(RowIcon(icon));
        var words = new StackPanel { Spacing = 2, VerticalAlignment = VerticalAlignment.Center, Children = { new TextBlock { Text = title, FontSize = 14, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap } } };
        if (detail.Length > 0) words.Children.Add(Muted(detail));
        if (more is not null) words.Children.Add(more);
        Grid.SetColumn(words, 1);
        g.Children.Add(words);
        if (action is FrameworkElement a) { Grid.SetColumn(a, 2); a.VerticalAlignment = VerticalAlignment.Center; g.Children.Add(a); }
        var b = new Border { Child = g, Padding = new Thickness(20, 12, 20, 12), MinHeight = 68 };
        Soft(b);
        return Join(b);
    }

    static Border Toggle(string? icon, string title, string detail, bool on, Action<bool> set, bool enabled = true)
    {
        var t = new ToggleSwitch { IsOn = on, OnContent = "", OffContent = "", MinWidth = 0, Width = 40, IsEnabled = enabled };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(t, title);
        // (a change that failed puts the switch back, so it shows what is true)
        var undoing = false;
        t.Toggled += (_, _) =>
        {
            if (undoing) return;
            try { set(t.IsOn); }
            catch (Exception e) { App.Log(e); undoing = true; t.IsOn = !t.IsOn; undoing = false; }
        };
        return Row(icon, title, detail, t);
    }


    static void OpenFolder(string dir)
    {
        try { Directory.CreateDirectory(dir); Process.Start(new ProcessStartInfo(dir) { UseShellExecute = true, Verb = "open" }); }
        catch (Exception e) { App.Log(e); }
    }
}
