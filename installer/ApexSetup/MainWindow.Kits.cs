using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using static ApexSetup.Strings;

namespace ApexSetup;

// Test kits in Your reports (Kits, docs/features/launcher/test-kits.md): a block in the report's card between its title and its
// timeline, with Install while one is ready and Works now / Still broken once it is in the game. Apex Radiance's (or Sims 3
// Modernization's) updates wait while a kit holds them, and the kit comes out once the released versions have its fixes.
public sealed partial class MainWindow
{
    const string KitPlan = "kit"; // (Elevation's --open for the administrator copy, which has no window)

    // the kits of the player's reports, by report number: the release, its manifest, or why it was refused
    readonly Dictionary<(string Repo, int Report), (KitRelease Release, KitManifest? Manifest, string? Refused)> _kits = [];
    DateTime _kitsAt;
    bool _kitBusy;
    KitState? _kit = Kits.Active();

    static KitManifest? KitManifestOf(KitState st)
    {
        try { return KitManifest.Parse(File.ReadAllBytes(Path.Combine(st.Dir, "manifest.json"))); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { App.Log(e); return null; }
    }

    // a kit in this game holds its part's updates until it comes out
    bool KitHolds(bool apex) => _kit is { } k && _game is { } g && string.Equals(k.Bin, g.Bin, StringComparison.OrdinalIgnoreCase) && (apex ? k.HoldsApex : k.HoldsOurs);

    // ---------- reading ----------

    // at start and at most once an hour (GitHub allows 60 reads an hour without sign-in)
    async Task KitsRefresh()
    {
        if (DateTime.UtcNow - _kitsAt < TimeSpan.FromHours(1)) return;
        _kitsAt = DateTime.UtcNow;
        if (_kit is { Phase: not "installed" }) await KitRemove(quiet: true); // (an install or removal cut short)
        var reports = Kits.ReportsOf(SentNow.Where(r => !SentReports.Finished.Contains(r.State)));
        if (_kit is { } a && !reports.Contains((a.Repo, a.Report))) reports.Add((a.Repo, a.Report));
        try
        {
            foreach (var k in await Kits.ListAsync(IssueHttp, reports))
            {
                if (_kits.TryGetValue((k.Repo, k.Report), out var had) && had.Release.Tag == k.Tag && had.Refused is null) continue;
                try { _kits[(k.Repo, k.Report)] = (k, await Kits.PeekAsync(k), null); }
                catch (Exception e) when (e is KitException or InvalidDataException or HttpRequestException or IOException or SetupException or TaskCanceledException)
                {
                    App.Log(e);
                    _kits[(k.Repo, k.Report)] = (k, null, e is KitException ke ? ke.Message : "The test fix could not be read. Try again later.");
                }
            }
        }
        catch (Exception e) when (e is HttpRequestException or TaskCanceledException or System.Text.Json.JsonException) { App.Log(e); }
        await KitAfter();
        ReportsChanged();
    }

    // the kit in the game: is it in a release now, is an answer waiting to go, and out once it is released or expired
    async Task KitAfter()
    {
        if (_kit is not { } st || KitManifestOf(st) is not { } m) return;
        if (!st.Covered)
            try { st.Covered = await Kits.Released(IssueHttp, m, _latest.GetValueOrDefault(Releases.Apex)?.Tag, _latest.GetValueOrDefault(Releases.Modernization)?.Tag); }
            catch (Exception e) when (e is HttpRequestException or TaskCanceledException or System.Text.Json.JsonException or InvalidOperationException) { App.Log(e); }
        // (a removal that finished meanwhile is not undone by this copy of the record)
        try { if (!_kitBusy && Kits.Active()?.KitId == st.KitId) Kits.Store(st); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
        await KitSend(st, m);
        if (st.Covered || m.Expires <= DateTime.UtcNow) await KitRemove(quiet: true);
    }

    // the player's answer and the counters to the relay, each once; kept for later when signed out or offline
    bool _kitSending;
    async Task KitSend(KitState st, KitManifest m)
    {
        if (_kitSending) return;
        var counters = Kits.Confirmed(st, m) && !st.CountersSent && st.Answer != "broken";
        var answer = st.Answer is not null && !st.AnswerSent;
        if (!counters && !answer || RelaySessionStore.Load() is not { } session || _game is not { } g) return;
        var edition = Kits.EditionId(g);
        _kitSending = true;
        try
        {
            if (answer && (await Relay.KitFeedback(session.Token, st.Report, Kits.Feedback(st, m, "player", st.Answer!, edition, _state?.ApexVersion))).Ok) st.AnswerSent = true;
            if (counters && (await Relay.KitFeedback(session.Token, st.Report, Kits.Feedback(st, m, "counters", "works", edition, _state?.ApexVersion))).Ok) st.CountersSent = true;
            try { if (!_kitBusy && Kits.Active()?.KitId == st.KitId) Kits.Store(st); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
        }
        finally { _kitSending = false; }
    }

    // after a session: the checks counted in the logs it wrote
    async void KitSession(DateTime started)
    {
        try
        {
            if (_kit is not { Phase: "installed" } st || KitManifestOf(st) is not { } m || (Games.FromFolder(st.Bin) ?? _game) is not { } g) return;
            var docs = Scan.DocumentsFor(g);
            st.Sessions++;
            await Task.Run(() => Kits.Count(st, m, docs, started)); // (whole logs: off the window's thread)
            Kits.Store(st);
            await KitAfter();
        }
        catch (Exception e) { App.Log(e); }
    }

    // ---------- install, removal, answers ----------

    async Task KitInstall(KitRelease k)
    {
        if (_game is not { } g || _state is not { } s || _kitBusy) return;
        if (_running || Games.IsRunning()) { await Message(T("Close the game first"), T("The test fix goes in while the game is closed.")); return; }
        _kitBusy = true;
        ReportsChanged();
        string? error = null;
        try
        {
            await Kits.FetchAsync(k);
            var dir = Kits.DirOf(k.Repo, k.Tag);
            var docs = Docs;
            await KitInGame(g, () => Kits.Install(k.Repo, dir, g, s, docs, DateTime.UtcNow), new() { ["action"] = "install", ["repo"] = k.Repo, ["dir"] = dir });
        }
        catch (OperationCanceledException) { }
        catch (KitException e) { error = T(e.Message, e.Arg); }
        catch (Exception e) { App.Log(e); error = ErrorText(e); }
        finally { _kitBusy = false; _kit = Kits.Active(); }
        RefreshGame();
        ReportsChanged();
        if (error is not null) await Message(T("The test fix was not installed"), error);
    }

    // quiet: on its own (released, expired, cut short): never a Windows prompt, never a message; tried again later
    async Task KitRemove(bool quiet = false)
    {
        if (_kit is not { } st || _kitBusy) return;
        var g = Games.FromFolder(st.Bin) ?? _game;
        if (_running || Games.IsRunning() || g is null)
        {
            if (!quiet) await Message(T("Close the game first"), T("The test fix comes out while the game is closed."));
            return;
        }
        if (quiet && !Elevation.IsElevated && !Elevation.CanWrite(g.Bin)) return;
        _kitBusy = true;
        ReportsChanged();
        string? error = null;
        var docs = Scan.DocumentsFor(g);
        try { await KitInGame(g, () => Kits.Remove(st.Bin, docs), new() { ["action"] = "remove" }); }
        catch (OperationCanceledException) { }
        catch (KitException e) { error = T(e.Message, e.Arg); }
        catch (Exception e) { App.Log(e); error = ErrorText(e); }
        finally { _kitBusy = false; _kit = Kits.Active(); }
        RefreshGame();
        ReportsChanged();
        if (error is not null && !quiet) await Message(T("The test fix was not removed"), error);
    }

    // Play, once the game ran with a test fix and the player has not answered: before the start, as the updates ask, did it
    // fix the problem; Still broken asks what still happens. The answer goes to the relay and the game starts; Ask me later
    // asks again at the next start.
    async Task<bool> KitAskFirst(Game g)
    {
        if (_kit is not { Phase: "installed", Answer: null, Sessions: > 0 } st || !string.Equals(st.Bin, g.Bin, StringComparison.OrdinalIgnoreCase)
            || KitManifestOf(st) is not { } m) return true;
        var r = await ShowDialog(new ContentDialog
        {
            Tag = "flask-conical", Title = T("Did the test fix work?"),
            Content = T("You played with the test fix for your report #{0}: {1}. Is the problem gone?", st.Report, m.Title),
            PrimaryButtonText = T("Works now"), SecondaryButtonText = T("Still broken"), CloseButtonText = T("Ask me later"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
        });
        if (r == ContentDialogResult.None) return true;
        var answer = r == ContentDialogResult.Primary ? "works" : "broken";
        if (answer == "broken")
        {
            var what = new TextBox { AcceptsReturn = true, TextWrapping = TextWrapping.Wrap, Height = Design.Space.X16 * 2, PlaceholderText = T("What still happens, and when?") };
            AutomationProperties.SetName(what, T("What still happens, and when?"));
            var body = new StackPanel { Spacing = Design.Space.HeadToBody, Width = Design.Dialogs.Medium,
                Children = { new TextBlock { Text = T("Tell the developers what still goes wrong with the test fix in."), TextWrapping = TextWrapping.Wrap }, what } };
            var d = new ContentDialog { Tag = "flask-conical", Title = T("Still broken"), Content = body, PrimaryButtonText = T("Send"), CloseButtonText = T("Skip"),
                DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot };
            what.Loaded += (_, _) => what.Focus(FocusState.Programmatic);
            if (await ShowDialog(d) == ContentDialogResult.Primary) st.Note = what.Text.Trim();
        }
        (st.Answer, st.AnswerSent) = (answer, false);
        try { Kits.Store(st); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
        ReportsChanged();
        _ = KitSend(st, m); // (the game starts meanwhile; kept for later when offline)
        return true;
    }

    async Task KitAnswer(string answer)
    {
        if (_kit is not { } st) return;
        (st.Answer, st.AnswerSent) = (answer, false);
        try { Kits.Store(st); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
        ReportsChanged();
        if (answer == "broken") await SendLogsDialog(T("Still broken with the test fix {0} (report #{1}).", st.KitId, st.Report) + "\n");
        if (KitManifestOf(st) is { } m) await KitSend(st, m);
    }

    // Game\Bin's part: here when this copy may write there, else in a copy run as administrator, without a window
    async Task KitInGame(Game g, Action here, Dictionary<string, string> plan)
    {
        if (Elevation.IsElevated || Elevation.CanWrite(g.Bin)) { await Task.Run(here); return; }
        var exe = Environment.ProcessPath;
        if (exe is null || !await Confirm(T("Administrator permission needed"), T("Windows will ask for permission. Then your changes are applied."), T("Continue")))
            throw new OperationCanceledException();
        var said = Path.Combine(Paths.Ops, "kit-error.txt");
        try { File.Delete(said); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        var p = Elevation.StartMaintenance(exe, g.Bin, KitPlan, Elevation.SaveChoices(plan)) ?? throw new KitException("Windows did not get your permission. Try again and choose Yes when it asks.");
        using (p)
        {
            await p.WaitForExitAsync();
            if (p.ExitCode == 0) return;
            var why = File.Exists(said) ? File.ReadAllLines(said) : [];
            throw why.Length > 0 ? new KitException(why[0], why.Length > 1 ? why[1] : "") : new SetupException("The game's files could not be changed. Close the game and try again. The log has the details.");
        }
    }

    // the administrator copy: only a kit's own folder, and only install or remove, whatever the plan file says
    public static int? KitElevated(string? bin, string? screen, IReadOnlyList<string> args)
    {
        if (screen != KitPlan || bin is null || !Elevation.IsElevated) return null;
        try
        {
            if (Games.FromFolder(bin) is not { } g) return 1;
            var plan = Elevation.Choices(args);
            if (plan.GetValueOrDefault("action") == "install")
            {
                var dir = Path.GetFullPath(plan.GetValueOrDefault("dir") ?? "");
                var repo = plan.GetValueOrDefault("repo") ?? "";
                if (!Kits.Repos.Contains(repo) || !dir.StartsWith(Path.GetFullPath(Kits.Root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) return 1;
                Kits.Install(repo, dir, g, Scan.Run(g), Scan.DocumentsFor(g), DateTime.UtcNow);
            }
            else Kits.Remove(g.Bin, Scan.DocumentsFor(g)); // (the game's own record, never the launcher's data)
            return 0;
        }
        catch (KitException e)
        {
            try { Directory.CreateDirectory(Paths.Ops); File.WriteAllLines(Path.Combine(Paths.Ops, "kit-error.txt"), [e.Message, e.Arg]); } catch (Exception w) when (w is IOException or UnauthorizedAccessException) { App.Log(w); }
            return 2;
        }
        catch (Exception e) { App.Log(e); return 1; }
    }

    // ---------- in the report's card ----------

    static (string Repo, int Report) ReportKey(SentReport r) => Kits.ReportsOf([r]) is [var n] ? n : ("", -1);

    // what comes next for a report that has a kit or a notice; null keeps the usual line
    string? KitNext(SentReport r)
    {
        var n = ReportKey(r);
        if (_kit is { } st && (st.Repo, st.Report) == n) return st.Answer is null ? T("Next: your answer") : T("Next: an answer");
        if (_kits.TryGetValue(n, out var k) && k.Refused is null) return T("Next: you test the fix");
        if (r.Labels.Contains("fix-in-experimental")) return T("Fixed in the experimental build");
        if (r.Milestone is { Length: > 0 } ms) return T("Next: the fix ships in {0}", ms);
        return null;
    }

    // a fixed report whose milestone is the installed version, or older
    bool FixedHere(SentReport r)
    {
        if (r.State != "fixed" || r.Milestone is not { Length: > 0 } ms) return false;
        var have = r.Target == "apex" ? _state?.ApexVersion : Known(Components.Modernization);
        return have is { Length: > 0 } && have != "?" && !Releases.Newer(ms.TrimStart('v', 'V'), have);
    }

    // Option A of the design: a soft block with the flask, what the kit is, and its buttons
    FrameworkElement? KitBlock(SentReport r)
    {
        var n = ReportKey(r);
        var mine = _kit is { } st && (st.Repo, st.Report) == n ? st : null;
        var listed = _kits.TryGetValue(n, out var k);
        if (mine is null && !listed) return null;

        var g = new Grid { ColumnSpacing = Design.Space.IconToText };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        var tile = RowIcon("flask-conical");
        g.Children.Add(tile);
        var words = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(words, 1);
        g.Children.Add(words);
        var line = new TextBlock { FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap };
        UIElement? end = null;

        if (mine is not null)
        {
            words.Children.Add(Title(T("Test fix installed")));
            var runs = Kits.Runs(mine);
            var expired = KitManifestOf(mine)?.Expires <= DateTime.UtcNow;
            line.Text = mine.Phase != "installed" ? T("The test fix did not finish going in. Remove it to put your files back.")
                : expired ? T("This test fix has expired.")
                : mine.Covered ? T("The fix is in the latest update. Remove the test fix to get it.")
                : mine.Answer == "works" ? T("You said it works now. Thanks for testing.")
                : mine.Answer == "broken" ? T("You said it is still broken. The developers can see that.")
                : runs == 1 ? T("It ran once in the game. Is the problem gone?")
                : runs > 1 ? T("It ran {0} times in the game. Is the problem gone?", runs)
                : T("Play until the problem would show. Is it gone?");
            words.Children.Add(line);
            var asking = mine.Phase == "installed" && !mine.Covered && !expired;
            if (asking)
            {
                var acts = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2, Margin = new Thickness(0, Design.Space.X3 - Design.Space.TitleToSub, 0, 0) };
                var works = Button(T("Works now"), () => KitAnswer("works"), accent: true);
                var broken = Button(T("Still broken"), () => KitAnswer("broken"));
                AutomationProperties.SetAutomationId(works, "KitWorks");
                AutomationProperties.SetAutomationId(broken, "KitBroken");
                works.IsEnabled = broken.IsEnabled = !_kitBusy;
                acts.Children.Add(works);
                acts.Children.Add(broken);
                words.Children.Add(acts);
                tile.VerticalAlignment = VerticalAlignment.Top;
                words.VerticalAlignment = VerticalAlignment.Top;
            }
            var remove = Design.Parts.Icon("trash-2", T("Remove the test fix"));
            ToolTipService.SetToolTip(remove, T("Remove the test fix"));
            AutomationProperties.SetAutomationId(remove, "KitRemove");
            remove.IsEnabled = !_kitBusy;
            remove.Click += async (_, _) => await KitRemove();
            remove.VerticalAlignment = asking ? VerticalAlignment.Top : VerticalAlignment.Center;
            end = remove;
        }
        else
        {
            var why = k.Refused ?? (k.Manifest is { } m && _game is { } game && _state is { } s ? Kits.Problem(m, game, s, Docs, DateTime.UtcNow) : null);
            words.Children.Add(Title(why is null ? T("Test fix ready") : T("Test fix unavailable")));
            if (why is not null)
            {
                line.Text = T(why, k.Manifest?.Apex?.BaseRelease ?? "");
                line.Foreground = Res("ApexWarningBrush");
            }
            else
            {
                var man = k.Manifest!;
                var until = Day(man.Expires.ToLocalTime());
                line.Text = man.Apex is not null && man.Ours is not null ? T("Changes Apex Radiance and Sims 3 Modernization · until {0}", until)
                    : man.Apex is not null ? T("Changes Apex Radiance · until {0}", until) : T("Changes Sims 3 Modernization · until {0}", until);
                var install = Button(T("Install"), () => KitInstall(k.Release), accent: true);
                install.Content = Labeled("download", (string)install.Content);
                install.IsEnabled = !_kitBusy && _game is not null;
                install.VerticalAlignment = VerticalAlignment.Center;
                AutomationProperties.SetAutomationId(install, "KitInstall");
                end = install;
            }
            words.Children.Add(line);
        }
        if (end is not null) { Grid.SetColumn((FrameworkElement)end, 2); g.Children.Add(end); }
        return new Border { Background = Res("ApexPillBrush"), CornerRadius = new CornerRadius(Design.Radius.Tile), Padding = new Thickness(Design.Space.X4), Child = g };

        static TextBlock Title(string t) => new() { Text = t, FontSize = Design.TextSize.Body, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
    }
}
