using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using static ApexSetup.Strings;

namespace ApexSetup;

// A save's own experience (SaveExperiences): its mod profile, its game options and its graphics, set on the save's page
// and put in place by Play.
public sealed partial class MainWindow
{
    // the options a toggle of the game's own stands for (one switch for the four seasons, one for the weather...)
    static readonly (string Icon, string Title, string[] Keys)[] ExperienceToggles =
    [
        ("baby", "Aging", ["enableaging"]),
        ("leaf", "Seasons", ["springenabled", "summerenabled", "fallenabled", "winterenabled"]),
        ("snowflake", "Weather", ["rainenabled", "snowenabled", "hailenabled", "fogenabled"]),
        ("moon", "Lunar cycle", ["enablelunarcycle"]),
        ("wand-sparkles", "Supernaturals", ["enablevampires", "enablewerewolves", "enablefairies", "enablewitches"]),
        ("book-open", "Story progression", ["enablestoryprogression"]),
        ("star", "Celebrities", ["enablecelebrities"]),
        ("paw-print", "Pets", ["enablepets", "enablehorses"]),
    ];
    static readonly string[] LifeStages = ["agingstagelengthbaby", "agingstagelengthtoddler", "agingstagelengthchild", "agingstagelengthteen",
        "agingstagelengthyoungadult", "agingstagelengthadult", "agingstagelengthelder"];

    static bool OnIn(IReadOnlyDictionary<string, string> o, string[] keys) => keys.Any(k => o.GetValueOrDefault(k)?.Trim() is "1" or "true");

    void ExperiencePart(StackPanel host, SaveLook l)
    {
        var save = l.Save.Name;
        var e = SaveExperiences.Of(save);
        var others = SaveExperiences.Load().Saves.Keys.Where(k => !k.Equals(save, StringComparison.OrdinalIgnoreCase)).OrderBy(k => k, StringComparer.CurrentCultureIgnoreCase).ToList();
        // on the section's line: the switch that turns it off and on (its choices stay), and the rest in More
        var use = new ToggleSwitch { IsOn = !e.Off, OnContent = "", OffContent = "", MinWidth = 0, Width = 40, VerticalAlignment = VerticalAlignment.Center, Visibility = e.Empty ? Visibility.Collapsed : Visibility.Visible };
        AutomationProperties.SetName(use, T("Use this save's experience"));
        AutomationProperties.SetAutomationId(use, "SaveExperienceUse");
        ToolTipService.SetToolTip(use, T("Use this save's experience"));
        use.Toggled += (_, _) => { if (use.IsOn != e.Off) return; e.Off = !use.IsOn; KeepExperience(() => SaveExperiences.Set(save, e)); FillSaves(); };
        var menu = new MenuFlyout { Placement = FlyoutPlacementMode.BottomEdgeAlignedRight };
        var from = new MenuFlyoutSubItem { Text = T("Copy from another save"), Icon = MenuIcon("copy"), IsEnabled = others.Count > 0 };
        foreach (var o in others)
        {
            var text = _savesNow?.Entries.FirstOrDefault(x => x.Look?.Save.Name == o) is { } en ? en.Name + " · " + o : o;
            from.Items.Add(MenuItem(text, () =>
            {
                var was = SaveExperiences.Of(save);
                if (!KeepExperience(() => SaveExperiences.Renamed(o, save, copy: true))) return;
                FillSaves();
                SavesSay(InfoBarSeverity.Success, T("Experience copied from {0}", text), "", T("Undo"), () => { KeepExperience(() => SaveExperiences.Set(save, was)); FillSaves(); });
            }, "save"));
        }
        menu.Items.Add(from);
        menu.Items.Add(new MenuFlyoutSeparator());
        var reset = MenuItem(T("Go back to the game's options"), () =>
        {
            var was = SaveExperiences.Of(save);
            if (!KeepExperience(() => SaveExperiences.Set(save, new SaveExperience()))) return;
            FillSaves();
            SavesSay(InfoBarSeverity.Success, T("{0} plays with the game's options", save), "", T("Undo"), () => { KeepExperience(() => SaveExperiences.Set(save, was)); FillSaves(); });
        }, "undo-2");
        reset.IsEnabled = !e.Empty;
        menu.Items.Add(reset);
        var more = MoreButton(T("More options") + ", " + T("This save's experience"), menu);
        AutomationProperties.SetAutomationId(more, "SaveExperienceMore");
        // (the switch says its state in words beside it, as Windows' own settings do)
        var state = Muted(e.Off ? T("Off") : T("On"));
        (state.VerticalAlignment, state.Visibility) = (VerticalAlignment.Center, use.Visibility);
        host.Children.Add(Section(T("This save's experience"), new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2, Children = { state, use, more } }));

        var rows = new StackPanel();
        AutomationProperties.SetName(rows, T("This save's experience"));
        // Mods: the profile Play switches to
        var profiles = ModProfiles.All();
        var mine = e.ModProfile is { } n ? profiles.FirstOrDefault(p => p.Name.Equals(n, StringComparison.OrdinalIgnoreCase)) : null;
        var pick = Id(Dims(Button(T("Change"), () => { })), "SaveExperienceMods");
        var choose = new MenuFlyout { Placement = FlyoutPlacementMode.BottomEdgeAlignedRight };
        void Profile(string text, string? name)
        {
            var i = new RadioMenuFlyoutItem { Text = text, GroupName = "profile", IsChecked = string.Equals(name, mine?.Name, StringComparison.OrdinalIgnoreCase) };
            i.Click += (_, _) => { e.ModProfile = name; KeepExperience(() => SaveExperiences.Set(save, e)); FillSaves(); };
            choose.Items.Add(i);
        }
        Profile(T("The mods as they are"), null);
        foreach (var p in profiles) Profile(p.Name, p.Name);
        if (profiles.Count == 0)
        {
            choose.Items.Add(new MenuFlyoutSeparator());
            choose.Items.Add(MenuItem(T("Make a profile in Mods"), () => Show(ModsScreen), "layers"));
        }
        pick.Flyout = choose;
        rows.Children.Add(Row("layers", T("Mods"), mine is null ? T("The mods as they are") : T("Profile {0}: {1} mods on", mine.Name, mine.Mods.Count(m => m.Value)), pick));
        rows.Children.Add(Row("gamepad-2", T("Game"), e.Game.Count == 0 ? T("The game's options") : GameSummary(e.Game), Id(Dims(Button(T("Change"), () => Safe(GameOptionsOf(l)))), "SaveExperienceGame")));
        rows.Children.Add(Row("monitor", T("Graphics"), e.Graphics.Count == 0 ? T("The game's graphics") : T("Its own graphics"), Id(Dims(Button(T("Change"), () => Safe(GraphicsOf(l)))), "SaveExperienceGraphics")));
        if (e.Off) rows.Opacity = 0.6;
        host.Children.Add(rows);
        var note = Muted(e.Off ? T("Off: this save plays with the game's options. Its own stay here for when you turn it back on.")
            : T("Applies when you play this save from Apex Launcher. Without its own, a save plays with the game's options."));
        (note.TextWrapping, note.Margin) = (TextWrapping.Wrap, new Thickness(0, Design.Space.X2, 0, 0));
        host.Children.Add(note);
    }

    static string GameSummary(IReadOnlyDictionary<string, string> o)
    {
        int Days(string k) => int.TryParse(o.GetValueOrDefault(k), out var d) ? d : 0;
        // (only what the save sets: a key it has no value of is the game's own)
        bool Has(params string[] keys) => keys.Any(o.ContainsKey);
        var parts = new List<string>();
        if (Has("enableaging") && !OnIn(o, ["enableaging"])) parts.Add(T("No aging"));
        else if (LifeStages.Sum(Days) is > 0 and var life) parts.Add(T("{0}-day lifespan", life));
        if (Has(ExperienceToggles[1].Keys))
            parts.Add(!OnIn(o, ExperienceToggles[1].Keys) ? T("No seasons") : Days("springlength") is > 0 and var season ? T("{0}-day seasons", season) : T("Seasons"));
        if (Has(ExperienceToggles[4].Keys)) parts.Add(OnIn(o, ExperienceToggles[4].Keys) ? T("Supernaturals on") : T("Supernaturals off"));
        if (Has("enablestoryprogression")) parts.Add(OnIn(o, ["enablestoryprogression"]) ? T("Story progression on") : T("Story progression off"));
        return parts.Count > 0 ? string.Join(" · ", parts) : T("Its own options");
    }

    // what Play says of a changed option: the switch it belongs to, the lifespan, or the rest together
    static string ChangedName(string key) =>
        ExperienceToggles.FirstOrDefault(x => x.Keys.Contains(key, StringComparer.OrdinalIgnoreCase)) is { Title: { } title } ? T(title)
        : LifeStages.Contains(key, StringComparer.OrdinalIgnoreCase) || key.Equals("aginginterval", StringComparison.OrdinalIgnoreCase) ? T("Lifespan")
        : key.EndsWith("length", StringComparison.OrdinalIgnoreCase) && key is not "lunarcyclelength" and not "lunarphaselength" ? T("Seasons")
        : T("Other options");

    // the save's game options: the game's own, or its own from the ones the game has now; its own are kept from the game
    // too, so what the player changes in the game's Options while playing the save stays with the save
    async Task GameOptionsOf(SaveLook l)
    {
        var save = l.Save.Name;
        var e = SaveExperiences.Of(save);
        var docs = Docs;
        var own = e.Game.Count > 0;
        // (the game's own fill what the save has no value of yet)
        var values = SaveExperiences.Snapshot(docs, graphics: false);
        foreach (var (k, v) in e.Game) values[k] = v;
        if (values.Count == 0) { await Message(T("The game's options weren't found"), T("Start the game once, then come back.")); return; }
        // the lifespan across, then the switches in two columns: the whole of it fits a window 720 high without scrolling
        var life = LifeStages.Sum(k => int.TryParse(values.GetValueOrDefault(k), out var d) ? d : 0);
        var columns = new Grid { ColumnSpacing = Design.Space.Grid };
        columns.ColumnDefinitions.Add(new ColumnDefinition());
        columns.ColumnDefinitions.Add(new ColumnDefinition());
        var halves = new[] { new StackPanel(), new StackPanel() };
        Grid.SetColumn(halves[1], 1);
        foreach (var h in halves) columns.Children.Add(h);
        var half = (ExperienceToggles.Length + 1) / 2;
        for (var i = 0; i < ExperienceToggles.Length; i++)
        {
            var (icon, title, keys) = ExperienceToggles[i];
            halves[i < half ? 0 : 1].Children.Add(Toggle(icon, T(title), "", OnIn(values, keys), on => { foreach (var k in keys) values[k] = on ? "1" : "0"; }));
        }
        var rows = new StackPanel { Spacing = Design.Space.Grid, Children = { new StackPanel { Children = { Row("calendar-clock", T("Lifespan"), T("{0} days · change it in the game's Options while you play", life), null) } }, columns } };
        var says = Muted("");
        void Say()
        {
            rows.Visibility = own ? Visibility.Visible : Visibility.Collapsed;
            says.Text = own ? T("Changes made in the game while you play it stay with it") : T("The same for every save");
        }
        var body = new StackPanel { Spacing = Design.Space.SectionToBody, Width = Design.Dialogs.Large };
        body.Children.Add(new Design.Segmented([("gamepad-2", T("The game's options")), ("save", T("Only for this save"))], own ? 1 : 0, k => { own = k == 1; Say(); }, fill: true));
        body.Children.Add(says);
        body.Children.Add(rows);
        Say();
        var d = new ContentDialog { Tag = "gamepad-2", Title = T("Game options of {0}", FamilyName(l.Save, l.Info)), Content = DialogScroll(body), PrimaryButtonText = T("Save"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot };
        if (await ShowDialog(d) != ContentDialogResult.Primary) return;
        e = SaveExperiences.Of(save); // (as it is now: the dialog was open a while)
        e.Game = own ? values : new(StringComparer.OrdinalIgnoreCase);
        KeepExperience(() => SaveExperiences.Set(save, e));
        FillSaves();
    }

    async Task GraphicsOf(SaveLook l)
    {
        var save = l.Save.Name;
        var e = SaveExperiences.Of(save);
        var own = e.Graphics.Count > 0;
        var says = Muted("");
        void Say() => says.Text = own ? T("The graphics the game has now, and what you change in the game while you play it") : T("The same for every save");
        var body = new StackPanel { Spacing = Design.Space.SectionToBody, Width = Design.Dialogs.Medium };
        body.Children.Add(new Design.Segmented([("monitor", T("The game's graphics")), ("save", T("Only for this save"))], own ? 1 : 0, k => { own = k == 1; Say(); }, fill: true));
        body.Children.Add(says);
        Say();
        var d = new ContentDialog { Tag = "monitor", Title = T("Graphics of {0}", FamilyName(l.Save, l.Info)), Content = body, PrimaryButtonText = T("Save"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot };
        if (await ShowDialog(d) != ContentDialogResult.Primary) return;
        e = SaveExperiences.Of(save);
        if (own == e.Graphics.Count > 0) return;
        e.Graphics = own ? SaveExperiences.Snapshot(Docs, graphics: true) : new(StringComparer.OrdinalIgnoreCase);
        KeepExperience(() => SaveExperiences.Set(save, e));
        FillSaves();
    }

    // a change to the saves' experiences; one another program keeps from being written is said, and what was done before it
    // (a save moved, copied or renamed) stays done
    bool KeepExperience(Action change)
    {
        try { change(); return true; }
        catch (Exception x) when (x is IOException or UnauthorizedAccessException)
        {
            App.Log(x);
            SavesSay(InfoBarSeverity.Warning, T("The save's experience could not be saved"), ErrorText(x));
            return false;
        }
    }

    // ---------- Play ----------

    // what Play changes for the save, said first when there is something; false: Cancel
    async Task<bool> ExperienceFirst(string? save)
    {
        _xpPlay = null;
        if (save is null || SaveExperiences.Of(save) is not { Empty: false, Off: false } e) return true;
        var docs = Docs;
        ModProfiles.Plan? plan = null;
        List<(string Key, string? From, string To)> changes;
        try
        {
            if (e.ModProfile is { } name && ModProfiles.All().FirstOrDefault(p => p.Name.Equals(name, StringComparison.OrdinalIgnoreCase)) is { } p)
            {
                ModProfiles.CheckCanSwitch();
                plan = ModProfiles.PlanFor(p, await ModsNow(), docs);
            }
            changes = SaveExperiences.Changes(e, SaveExperiences.Now(docs));
        }
        catch (Exception x) { App.Log(x); await Message(T("The save's experience can't be put in place"), ErrorText(x)); return false; }
        if (plan is { Same: true }) plan = null;
        // (nothing to say, but Play still records the save's options, so one the player changes in game goes back too)
        if (plan is null && changes.Count == 0) { _xpPlay = (save, null, e); return true; }

        var rows = new StackPanel();
        if (plan is not null)
            rows.Children.Add(Row("layers", T("Profile {0}", e.ModProfile!), T("Mods to turn on: {0}. Mods to turn off: {1}.", plan.TurnOn.Count, plan.TurnOff.Count), null));
        var game = changes.Where(c => !SaveExperiences.IsGraphics(c.Key)).ToList();
        if (game.Count > 0) rows.Children.Add(Row("gamepad-2", T("Game options"), string.Join(", ", game.Select(c => ChangedName(c.Key)).Distinct()), null));
        if (changes.Count > game.Count) rows.Children.Add(Row("monitor", T("Graphics"), T("Its own graphics"), null));
        var back = new CheckBox { IsChecked = _settings.ExperienceRestore, Content = new TextBlock { Text = T("Go back to the game's options when it closes"), TextWrapping = TextWrapping.Wrap } };
        back.Visibility = changes.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        var body = new StackPanel { Spacing = Design.Space.X4, Width = Design.Dialogs.Medium, Children = { Body(T("The game opens with this save's experience. Only what differs now changes:")), rows, back } };
        var d = new ContentDialog { Tag = "play", Title = T("Play {0}", _savesNow?.Entries.FirstOrDefault(x => x.Look?.Save.Name == save)?.Name ?? save), Content = DialogScroll(body), PrimaryButtonText = T("Play"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot };
        if (await ShowDialog(d) != ContentDialogResult.Primary) return false;
        if (back.IsChecked != _settings.ExperienceRestore) { _settings.ExperienceRestore = back.IsChecked == true; _settings.Save(); }
        _xpPlay = (save, plan, e);
        return true;
    }
    (string Save, ModProfiles.Plan? Plan, SaveExperience Exp)? _xpPlay;

    // right before the start: the profile's mods and the save's options in place. The mods are planned again here (the
    // backups before Play can take minutes) and switched off the UI thread; when that fails the player chooses: false is Cancel
    async Task<bool> ExperienceApply()
    {
        if (_xpPlay is not { } x || DryRun) return true;
        var docs = Docs;
        try
        {
            if (x.Plan is not null && x.Exp.ModProfile is { } name && ModProfiles.All().FirstOrDefault(p => p.Name.Equals(name, StringComparison.OrdinalIgnoreCase)) is { } profile)
            {
                ModProfiles.CheckCanSwitch();
                var plan = ModProfiles.PlanFor(profile, await ModsNow(), docs);
                var was = ModProfiles.Active();
                // (the window and Quit wait while mods move)
                var done = plan.Same ? [] : await ModWork(() => ModProfiles.Apply(plan.TurnOn, plan.TurnOff, docs, name));
                ModProfiles.SetActive(name);
                _xpMods = (done, was, docs);
            }
        }
        catch (Exception e)
        {
            App.Log(e);
            if (!await Confirm(T("The save's experience can't be put in place"), ErrorText(e), T("Play anyway"))) return false;
        }
        try { SaveExperiences.Apply(x.Save, docs, x.Exp, _settings.ExperienceRestore); }
        catch (Exception e)
        {
            App.Log(e);
            if (!await Confirm(T("The save's experience can't be put in place"), ErrorText(e), T("Play anyway"))) return false;
        }
        return true;
    }

    // the mods a save's profile switched for this game, the profile on before, and the Documents folder
    (List<ModFile> Done, string? Was, string Docs)? _xpMods;

    // the game closed: what the player changed stays with the save, the game's own options come back, and so do the mods that
    // were on before the save's profile (the next save would play, and save, with them otherwise)
    void ExperienceAfter()
    {
        if (Games.IsRunning() || DryRun) return;
        if (_xpMods is { } m)
        {
            _xpMods = null;
            _ = ModsBack(m);
        }
        try
        {
            if (SaveExperiences.Load().Applied is { } a) { SaveExperiences.Capture(a.Save, a.Docs, a.Wrote); SaveExperiences.Restore(); }
            else if (_xpPlay is { } x) SaveExperiences.Capture(x.Save, Docs, x.Exp.Game.Concat(x.Exp.Graphics).ToDictionary(kv => kv.Key, kv => kv.Value, StringComparer.OrdinalIgnoreCase));
        }
        catch (Exception e) { App.Log(e); }
        _xpPlay = null;
    }

    async Task ModsBack((List<ModFile> Done, string? Was, string Docs) m)
    {
        try
        {
            if (m.Done.Count > 0) await ModWork(() => ModProfiles.Apply([.. m.Done.Where(x => !x.Enabled)], [.. m.Done.Where(x => x.Enabled)], m.Docs));
            ModProfiles.SetActive(m.Was);
        }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Warning, T("The save's experience can't be put in place"), ErrorText(e)); }
    }
}
