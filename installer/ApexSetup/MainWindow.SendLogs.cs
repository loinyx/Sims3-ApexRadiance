using System.Diagnostics;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Documents;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using static ApexSetup.Strings;

namespace ApexSetup;

// Report a problem: one dialog from Health sends the logs of the game, Sims 3 Modernization, Apex Radiance and Sims3SettingsSetter
// with the captures the game's Report a problem page saved (SendLogs, GameCaptures) to the relay (RelayClient) after a Discord or
// GitHub sign-in, all inside that one dialog. Each report sent is kept (SentReports) and followed on its GitHub issue: Health's row
// says the newest one's state, its page lists them all, Home says once when a developer answered. When sending fails the zip stays in
// ApexReports and the prefilled GitHub issue opens as before (SendLogsFallback).
public sealed partial class MainWindow
{
    const string ReportsPage = "reports";
    static readonly HttpClient RelayHttp = new() { Timeout = TimeSpan.FromMinutes(5) };
    static readonly HttpClient IssueHttp = new() { Timeout = TimeSpan.FromSeconds(20) };
    RelayClient Relay => new(RelayHttp, _settings.RelayUrl.Length > 0 ? _settings.RelayUrl : RelayClient.DefaultBaseUrl);
    List<SentReport>? _reports;
    List<SentReport> SentNow => _reports ??= SentReports.Load();
    bool ReportsUnread => SentNow.Any(r => r.Unread);

    static void OpenShell(string what, string? args) => Process.Start(new ProcessStartInfo(what, args ?? "") { UseShellExecute = true })?.Dispose();

    // ---------- following the reports ----------

    // when the launcher starts and every 30 minutes: a report whose issue changed is marked unread
    async Task ReportsLoop()
    {
        while (true)
        {
            if (SentNow.Any(r => !SentReports.Finished.Contains(r.State)))
                try
                {
                    if (await SentReports.Refresh(IssueHttp)) { _reports = null; ReportsChanged(); }
                }
                catch (Exception e) { App.Log(e); }
            try { await KitsRefresh(); } catch (Exception e) { App.Log(e); }
            await Task.Delay(TimeSpan.FromMinutes(30));
        }
    }

    void ReportsChanged()
    {
        HealthBadgeNow();
        if (_step == HealthScreen) BuildHealth();
        else if (_step == Home) BuildHome();
    }

    // Health's dot in the menu: amber for what needs the player, the accent for a report answered and not yet seen
    void HealthBadgeNow()
    {
        var needs = _game is not null && _healthState != HealthState.Ready;
        HealthBadge.Visibility = needs || ReportsUnread ? Visibility.Visible : Visibility.Collapsed;
        HealthBadge.Background = Res(needs ? "ApexWarningBrush" : "ApexAccentBrush");
    }

    void OpenReports()
    {
        if (_step != HealthScreen) Show(HealthScreen);
        HealthGo(ReportsPage);
    }

    string ReportState(string state) => state switch
    {
        "seen" => T("Seen"), "answered" => T("Answered"), "fixed" => T("Fixed"), "notplanned" => T("Not planned"), "duplicate" => T("Already reported"), _ => T("Sent"),
    };

    static string? StateTone(string state) => state switch { "answered" => "Accent", "fixed" => "Success", _ => null };

    string ReportTarget(string target) => target switch { "modernization" => "Sims 3 Modernization", "unsure" => T("Not sure"), _ => "Apex Radiance" };

    // a report's state in words, in its tone (Answered in the accent, Fixed in green)
    Run StateRun(string state) => new()
    {
        Text = ReportState(state), FontWeight = FontWeights.SemiBold,
        Foreground = Res(StateTone(state) switch { "Accent" => "ApexAccentTextBrush", "Success" => "ApexSuccessBrush", _ => "ApexSoftTextBrush" }),
    };

    // Health's own card for it, right under the state: what it does or where the newest report is, Your reports once there is
    // one, and Send report in the accent. A card on its own, so as far from its edges on every side (CardPad)
    Border ReportHealthCard()
    {
        var last = SentNow.FirstOrDefault();
        var g = new Grid { ColumnSpacing = Design.Space.IconToText };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        var icon = RowIcon("bug");
        icon.VerticalAlignment = VerticalAlignment.Center;
        g.Children.Add(icon);
        var title = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2 };
        title.Children.Add(new TextBlock { Text = T("Report a problem"), FontSize = Design.TextSize.Body, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
        if (last?.Unread == true)
            title.Children.Add(new Border { Width = Design.Space.X2, Height = Design.Space.X2, CornerRadius = new CornerRadius(Design.Space.X1), Background = Res("ApexAccentBrush"), VerticalAlignment = VerticalAlignment.Center });
        var line = new TextBlock { FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis, TextWrapping = TextWrapping.NoWrap };
        if (last is null) line.Text = T("Sends your logs and the captures you saved in the game to the developers");
        else
        {
            line.Inlines.Add(StateRun(last.State));
            line.Inlines.Add(new Run { Text = " · " + last.Title + " · " + Day((last.ReplyAt ?? last.Sent).ToLocalTime()) });
        }
        var words = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center, Children = { title, line } };
        Grid.SetColumn(words, 1);
        g.Children.Add(words);
        var acts = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2, VerticalAlignment = VerticalAlignment.Center };
        if (last is not null)
        {
            var see = Button(T("Your reports"), OpenReports);
            AutomationProperties.SetAutomationId(see, "HealthReports");
            acts.Children.Add(see);
        }
        var send = Button(T("Send report"), SendReport, accent: true);
        AutomationProperties.SetAutomationId(send, "HealthSendLogs");
        acts.Children.Add(send);
        Grid.SetColumn(acts, 2);
        g.Children.Add(acts);
        var card = Glass(g);
        card.Padding = new Thickness(Design.Space.CardPad);
        return card;
    }

    // (a failure before the dialog shows is told, not a button that silently does nothing)
    async void SendReport()
    {
        try { await SendLogsDialog(); }
        catch (Exception e) { App.Log(e); await Message(T("The launcher could not finish"), ErrorText(e)); }
    }

    // ---------- the page of reports ----------

    void HealthReports(StackPanel body)
    {
        var all = SentNow;
        var acts = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2 };
        var help = Button(T("How reports work"), ShowReportsHelp);
        var send = Button(T("Send report"), SendReport, accent: true);
        AutomationProperties.SetAutomationId(send, "HealthSendLogs");
        AutomationProperties.SetAutomationId(help, "HealthReportsHelp");
        acts.Children.Add(help);
        acts.Children.Add(send);
        HealthHead(body, T("Your reports"), T("What happened to the reports you sent"), acts);
        if (all.Any(r => r.Unread))
        {
            foreach (var r in all) r.Unread = false;
            try { SentReports.Store(all); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
            HealthBadgeNow();
        }
        // (a finished report whose kit is still in the game keeps its card: the kit is taken out there)
        bool Open(SentReport r) => !SentReports.Finished.Contains(r.State) || _kit is { } k && (k.Repo, k.Report) == ReportKey(r);
        var open = all.Where(Open).ToList();
        var done = all.Where(r => !Open(r)).ToList();
        if (open.Count > 0)
        {
            var list = new StackPanel { Spacing = Design.Space.Grid };
            foreach (var r in open) list.Children.Add(ReportCard(r));
            body.Children.Add(Section(done.Count > 0 ? T("In progress") : null, list));
        }
        if (done.Count > 0)
            body.Children.Add(Section(open.Count > 0 ? T("Finished") : null, Rows(done.Select(r =>
            {
                var ends = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2, Children = { Design.Parts.Chip(null, ReportState(r.State), tone: StateTone(r.State)) } };
                if (IssueOf(r) is { } u)
                {
                    var link = Design.Parts.Icon("external-link", T("Open on GitHub"));
                    link.Click += (_, _) => OpenShell(u.AbsoluteUri, null);
                    ToolTipService.SetToolTip(link, T("Open on GitHub"));
                    ends.Children.Add(link);
                }
                return (UIElement)Line(IconTile(r.State switch { "fixed" => "circle-check", "duplicate" => "copy", _ => "ban" }, ((SolidColorBrush)Res(r.State == "fixed" ? "ApexSuccessBrush" : "ApexMutedBrush")).Color),
                    r.Title, $"{ReportTarget(r.Target)} · {Day((r.ClosedAt ?? r.Sent).ToLocalTime())} · {r.Id}" + (FixedHere(r) ? " · " + T("Fixed in your installed version") : ""), ends);
            }))));

        static StackPanel Section(string? title, UIElement content)
        {
            var s = new StackPanel();
            if (title is not null) s.Children.Add(SectionTitle(title));
            s.Children.Add(content);
            return s;
        }
    }

    static Uri? IssueOf(SentReport r) => Uri.TryCreate(r.IssueUrl, UriKind.Absolute, out var u) && u.Scheme == "https" ? u : null;

    // a report on its way: its title, where it went and its state over a timeline, newest first, as a parcel's tracking
    Border ReportCard(SentReport r)
    {
        var s = new StackPanel { Spacing = Design.Space.HeadToBody };
        var head = new Grid { ColumnSpacing = Design.Space.X3 };
        foreach (var w in new[] { new GridLength(1, GridUnitType.Star), GridLength.Auto, GridLength.Auto }) head.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        var words = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center };
        words.Children.Add(new TextBlock { Text = r.Title, FontSize = Design.TextSize.Body, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
        words.Children.Add(new TextBlock { Text = $"{ReportTarget(r.Target)} · {r.Id}", FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
        head.Children.Add(words);
        var chip = Design.Parts.Chip(null, ReportState(r.State), tone: StateTone(r.State));
        Grid.SetColumn(chip, 1);
        head.Children.Add(chip);
        if (IssueOf(r) is { } u)
        {
            var go = Button(r.State == "answered" ? T("Read and reply") : T("Open on GitHub"), () => OpenShell(u.AbsoluteUri, null));
            go.Content = Labeled("external-link", (string)go.Content);
            go.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(go, 2);
            head.Children.Add(go);
        }
        s.Children.Add(head);
        if (KitBlock(r) is { } kit) s.Children.Add(kit);
        s.Children.Add(Timeline(r));
        var card = Glass(s);
        card.Padding = new Thickness(Design.Space.CardPad);
        return card;
    }

    // what happened to a report, newest first: what comes next (a hollow dot), then each step with its time; the newest step's
    // dot is lit, and a developer's reply sits inside its step
    FrameworkElement Timeline(SentReport r)
    {
        var steps = new List<(string Title, DateTime? At, string? Reply)>();
        if (r.ReplyAt is { } answered || r.State == "answered") steps.Add((T("Answered by {0}", r.ReplyBy ?? T("a developer")), r.ReplyAt, r.Reply));
        if (r.State is "seen" or "answered") steps.Add((T("Seen by a developer"), r.SeenAt, null));
        var logs = r.Logs == 1 ? T("1 log") : T("{0} logs", r.Logs);
        var files = r.Captures == 0 ? logs : (r.Captures == 1 ? T("1 capture") : T("{0} captures", r.Captures)) + ", " + logs;
        steps.Add((r.Logs + r.Captures > 0 ? T("Sent with {0}", files) : T("Sent"), r.Sent, null));
        var next = KitNext(r) ?? r.State switch { "sent" => T("Next: a developer looks at it"), "seen" => T("Next: an answer"), _ => T("Next: a fix in an update") };

        var g = new Grid { ColumnSpacing = Design.Space.X3 };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(Design.Space.X5) });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        var rows = new List<(FrameworkElement Dot, FrameworkElement Words)>();
        rows.Add((Dot(hollow: true), new TextBlock { Text = next, FontSize = Design.TextSize.Body, LineHeight = 20, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap }));
        for (int i = 0; i < steps.Count; i++)
        {
            var (title, at, reply) = steps[i];
            var now = i == 0;
            var w = new StackPanel { Spacing = Design.Space.X2 };
            var line = new TextBlock { FontSize = Design.TextSize.Body, LineHeight = 20, TextWrapping = TextWrapping.Wrap };
            line.Inlines.Add(new Run { Text = title, FontWeight = now ? FontWeights.SemiBold : FontWeights.Normal, Foreground = Res(now ? "TextFillColorPrimaryBrush" : "ApexSoftTextBrush") });
            if (at is { } t) line.Inlines.Add(new Run { Text = " · " + Day(t.ToLocalTime(), hour: true), Foreground = Res("ApexMutedBrush") });
            w.Children.Add(line);
            if (reply is { Length: > 0 })
                w.Children.Add(new Border { Padding = new Thickness(Design.Space.X4, Design.Space.X3, Design.Space.X4, Design.Space.X3), CornerRadius = new CornerRadius(Design.Radius.Tile), Background = Res("ApexPillBrush"),
                    Child = new TextBlock { Text = reply, FontSize = Design.TextSize.Body, LineHeight = 22, Foreground = Res("ApexSoftTextBrush"), TextWrapping = TextWrapping.Wrap, MaxLines = 4, TextTrimming = TextTrimming.WordEllipsis } });
            rows.Add((Dot(lit: now), w));
        }
        // one rail behind every dot, from the first dot's centre to the last one's (the last step is one line, 20 high: its centre
        // is 10 from the bottom); each dot sits on it with the card's colour around, so the rail goes into it and out of it
        const double half = 10; // (half a step's first line, 20 high)
        // (what is still to come is grey, from the next step's hollow dot to the lit one; the way the report came is in the accent)
        var ahead = new Border { Width = 2, HorizontalAlignment = HorizontalAlignment.Center, Margin = new Thickness(0, half, 0, 0), Background = Res("ApexInputBorderHoverBrush") };
        g.Children.Add(ahead);
        var done = new Border { Width = 2, HorizontalAlignment = HorizontalAlignment.Center, Margin = new Thickness(0, half, 0, half), Background = Res("ApexAccentBrush") };
        Grid.SetRow(done, 1);
        Grid.SetRowSpan(done, rows.Count - 1);
        g.Children.Add(done);
        for (int i = 0; i < rows.Count; i++)
        {
            g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var last = i == rows.Count - 1;
            var dot = rows[i].Dot;
            dot.VerticalAlignment = VerticalAlignment.Top;
            dot.Margin = new Thickness(0, half - dot.Height / 2, 0, 0);
            Grid.SetRow(dot, i);
            g.Children.Add(dot);
            if (last && rows[i].Words is StackPanel { Children: [TextBlock tail] }) (tail.TextWrapping, tail.TextTrimming) = (TextWrapping.NoWrap, TextTrimming.CharacterEllipsis);
            rows[i].Words.Margin = new Thickness(0, 0, 0, last ? 0 : Design.Space.X5);
            Grid.SetRow(rows[i].Words, i);
            Grid.SetColumn(rows[i].Words, 1);
            g.Children.Add(rows[i].Words);
        }
        AutomationProperties.SetName(g, ReportState(r.State));
        return g;

        FrameworkElement Dot(bool lit = false, bool hollow = false)
        {
            var size = lit ? Design.Space.X3 : Design.Space.X2 + 2;
            var dot = new Border { Width = size, Height = size, CornerRadius = new CornerRadius(size / 2), HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center,
                Background = Res(hollow ? "ApexCardBrush" : "ApexAccentBrush"), BorderBrush = Res("ApexInputBorderHoverBrush"), BorderThickness = new Thickness(hollow ? 1.5 : 0) };
            if (!lit) return dot;
            // (the step it is at: a soft ring around the lit dot, on the card's own colour so the rail does not show through it)
            var ring = new Border { CornerRadius = new CornerRadius(Design.Space.X5 / 2), Background = Res("ApexAccentSoftBrush"), Child = dot };
            return new Border { Width = Design.Space.X5, Height = Design.Space.X5, CornerRadius = new CornerRadius(Design.Space.X5 / 2), Background = Res("ApexCardBrush"), Child = ring,
                HorizontalAlignment = HorizontalAlignment.Center };
        }
    }

    // ---------- how reports work ----------

    // a dialog in four steps, each told plainly: save it in the game (with a drawing of the menu's page), send it from here
    // (what goes along on its own), follow it (what each state means, and the account kept on this PC)
    async void ShowReportsHelp()
    {
        try { await ReportsHelp(); }
        catch (Exception e) { App.Log(e); }
    }

    async Task ReportsHelp()
    {
        // (four short pages, each whole on screen: a page that scrolled cut its last row at the footer)
        const int Last = 3;
        var page = 0;
        var body = new StackPanel { Width = Design.Dialogs.Large, Spacing = Design.Space.HeadToBody };
        var d = new ContentDialog
        {
            Tag = "book-open", Title = T("How reports work"), Content = DialogScroll(body, 820), PrimaryButtonText = T("Next"), CloseButtonText = T("Close"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
        };
        static TextBlock Line(string text) { var n = Muted(text); n.TextWrapping = TextWrapping.Wrap; return n; }
        // (facts, not choices: rows joined into one card, without hover)
        static StackPanel Facts(params (string Icon, string Title, string Text)[] all)
        {
            var list = new StackPanel();
            foreach (var (icon, title, text) in all) { var r = Row(icon, title, text, null); r.IsHitTestVisible = false; list.Children.Add(r); }
            return list;
        }
        void Fill()
        {
            body.Children.Clear();
            var head = new StackPanel { Spacing = Design.Space.TitleToSub };
            head.Children.Add(new TextBlock { Text = T("Step {0} of {1}", page + 1, Last + 1), FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush") });
            head.Children.Add(new TextBlock { Text = page switch { 0 => T("Save what went wrong in the game"), 1 => T("Pick the capture that fits"), 2 => T("Send it from the launcher"), _ => T("Follow it in Your reports") },
                FontSize = Design.TextSize.Lead, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
            body.Children.Add(head);
            if (page == 0)
            {
                body.Children.Add(Line(T("While the problem is on screen, open the Apex Radiance menu and go to Report a problem. Then pick what to save:")));
                body.Children.Add(GameMenuPicture.Make(k => T(k)));
            }
            else if (page == 1)
            {
                body.Children.Add(Facts(
                    ("film", T("Recording"), T("For something that goes wrong while you play: flicker, stutters, lights or effects that jump. Click Record and make it happen; it stops by itself after a minute. It is not a video.")),
                    ("sun", T("Lighting snapshot"), T("For a lamp or a room that stays lit wrong. Click Save: it keeps every lamp and room around you.")),
                    ("lightbulb", T("Light capture"), T("For one object or surface that looks wrong, such as a dark wall or a strange texture. Click Point, then click it in the game."))));
                body.Children.Add(Line(T("Everything you capture goes into one report, with the log and your settings. Send report in the game opens it here, ready to send. Their keys are in the menu's Settings › Shortcuts.")));
            }
            else if (page == 2)
            {
                body.Children.Add(Line(T("In Health, click Send report. Say what happened, add your captures with Add capture, and send. These files go along on their own, so you don't need to look for them:")));
                body.Children.Add(Facts(
                    ("gamepad-2", "The Sims 3", T("Script errors and crash files")),
                    ("sparkles", "Apex Radiance", T("The log of each game session, your settings and crash reports")),
                    ("monitor", T("RTX Remix and DXVK"), T("Logs and settings of the graphics bridge")),
                    ("wrench", T("Sims 3 Modernization and S3SS"), T("Their logs and settings")),
                    ("folder-open", T("Other logs"), T("Every other log in Game › Bin, and the launcher's own log"))));
                body.Children.Add(Line(T("Your Windows user name and PC name are removed from every file. Saves and mods are never sent. A report holds up to 24 MB, newest files first.")));
            }
            else
            {
                body.Children.Add(Line(T("Your report becomes an issue on GitHub with your title and what you wrote, so anyone can read those. Your files stay private: only the developers can open them, for 30 days.")));
                body.Children.Add(Facts(
                    ("eye", T("Seen"), T("A developer opened your report")),
                    ("sticky-note", T("Answered"), T("A developer replied. Open the report to read it")),
                    ("circle-check", T("Fixed"), T("A developer marked the problem as fixed"))));
                RelaySession? s = null;
                try { s = RelaySessionStore.Load(); } catch (Exception e) { App.Log(e); }
                var who = s is null ? null : s.User.Provider == "github" ? "GitHub" : "Discord";
                body.Children.Add(s is null
                    ? Facts(("user", T("Not signed in"), T("You sign in once, with Discord or GitHub, the first time you send")))
                    : Row("user", T("Signed in as {0}", s.User.Name), T("With {0}. You stay signed in on this PC until you sign out", who!), Button(T("Sign out"), async () =>
                    {
                        try { await Relay.SignOut(s.Token); } catch (Exception e) { App.Log(e); }
                        RelaySessionStore.Clear();
                        Fill();
                    })));
            }
            (d.PrimaryButtonText, d.CloseButtonText) = (page == Last ? T("Done") : T("Next"), page == 0 ? T("Close") : T("Back"));
            (d.Content as ScrollViewer)?.ChangeView(null, 0, null, true);
        }
        d.PrimaryButtonClick += (_, a) => { if (page < Last) { a.Cancel = true; page++; Fill(); } };
        d.CloseButtonClick += (_, a) => { if (page > 0) { a.Cancel = true; page--; Fill(); } }; // (Back, as Esc is)
        Fill();
        await ShowDialog(d);
    }

    // ---------- the dialog ----------

    static string CaptureIcon(string kind) => kind switch
    {
        "Recording" => "film", "Light capture" => "lightbulb", "Lighting snapshot" => "sun", "Session" => "layers", _ => "file-text",
    };

    static string CaptureKind(string kind) => kind switch
    {
        "Recording" => T("Recording"), "Light capture" => T("Light capture"), "Lighting snapshot" => T("Lighting snapshot"), "Session" => T("Report"), _ => T("Log and settings"),
    };

    // ---------- from the game's menu ----------

    // Apex Radiance's Report a problem page starts the launcher with --report, and the capture's folder after it when the player
    // pressed Send on one: the launcher opens Report a problem with that capture ticked (none given: the newest, as usual).
    // A launcher already running gets it through Paths.Ops\report-*.txt, as files handed from a second start.
    public const string ReportArg = "--report";

    public static (bool Asked, string? Capture) ReportIn(IReadOnlyList<string> args)
    {
        var i = args.ToList().FindIndex(a => a.Equals(ReportArg, StringComparison.OrdinalIgnoreCase));
        if (i < 0) return (false, null);
        var next = i + 1 < args.Count && !args[i + 1].StartsWith("--", StringComparison.Ordinal) ? args[i + 1] : null;
        return (true, next is { Length: > 0 } && Directory.Exists(next) ? next : null);
    }

    public static void HandReport(string? capture)
    {
        try { Directory.CreateDirectory(Paths.Ops); File.WriteAllText(Path.Combine(Paths.Ops, $"report-{Guid.NewGuid():N}.txt"), capture ?? ""); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
    }

    (bool Asked, string? Capture) _reportAsked;
    public void ReportWhenReady(string? capture) => _reportAsked = (true, capture);

    // the newest ask: the one given at start, else what a second start left
    async Task ReportPending()
    {
        var (asked, capture) = _reportAsked;
        _reportAsked = default;
        try
        {
            if (Directory.Exists(Paths.Ops))
                foreach (var f in Directory.EnumerateFiles(Paths.Ops, "report-*.txt").OrderBy(File.GetLastWriteTimeUtc))
                {
                    var c = File.ReadAllText(f).Trim();
                    File.Delete(f);
                    (asked, capture) = (true, c.Length > 0 && Directory.Exists(c) ? c : null);
                }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
        if (!asked || _game is null) return;
        Show(HealthScreen);
        await SendLogsDialog(null, capture is null ? null : new HashSet<string>(StringComparer.OrdinalIgnoreCase) { Path.TrimEndingDirectorySeparator(Path.GetFullPath(capture)) });
    }

    // (text, picked: the report as it was when How reports work was opened from it, brought back after the help)
    async Task SendLogsDialog(string? text = null, HashSet<string>? picked = null)
    {
        if (_game is not { } g) return;
        var (docs, bin) = (Docs, g.Bin);
        // (with Windows' record of the game's crashes of the last 30 days: the ones Apex Radiance wrote no report for are there too)
        var (items, captures) = await Task.Run(() => (SendLogs.Collect(bin, docs, App.LogPath, SendLogs.WriteWindowsEvents(Paths.Data, CrashEvidence.Windows(DateTime.Now.AddDays(-30))),
                SendLogsMods.Write(Paths.Data, docs)),
            GameCaptures.List(docs)));
        var crash = SendLogs.RecentCrash(items, DateTime.Now);
        var session = RelaySessionStore.Load();
        // (the newest captures of the last 3 days, up to 3 and 16 MB, start ticked)
        var ticked = new HashSet<GameCapture>();
        if (picked is not null) ticked.UnionWith(captures.Where(c => picked.Contains(Path.TrimEndingDirectorySeparator(Path.GetFullPath(c.Dir)))));
        else
            foreach (var c in captures.Take(3).Where(c => DateTime.Now - c.When < TimeSpan.FromDays(3)))
                if (ticked.Sum(t => t.Size) + c.Size <= 16L * 1024 * 1024) ticked.Add(c);
        var culprit = await Task.Run(() => SendLogs.Culprit(items, DateTime.Now));
        var provider = "discord";

        // (the composer: one field for what happened, and what goes with it as attachments in the field's tray. A crash
        // picks where the report goes; with none, Apex Radiance gets it and passes it on)
        var body = new StackPanel { Spacing = Design.Space.HeadToBody, Width = Design.Dialogs.Medium };
        var form = new StackPanel { Spacing = Design.Space.HeadToBody };
        body.Children.Add(form);
        static StackPanel Part(FrameworkElement head, params UIElement[] content)
        {
            var p = new StackPanel { Spacing = Design.Space.SectionToBody, Children = { head } };
            foreach (var c in content) p.Children.Add(c);
            return p;
        }
        static TextBlock Note(string text) { var n = Muted(text); n.TextWrapping = TextWrapping.Wrap; return n; }
        var clear = Res("ApexClearBrush");

        var what = new TextBox { AcceptsReturn = true, TextWrapping = TextWrapping.Wrap, Height = Design.Space.X16 * 2, BorderThickness = new Thickness(0), Background = clear,
            Padding = new Thickness(Design.Space.X4, Design.Space.X3, Design.Space.X4, Design.Space.X3), PlaceholderText = T("Describe what happened. For example: the kitchen goes dark when I turn on the ceiling lamp") };
        if (text is not null) what.Text = text;
        AutomationProperties.SetIsRequiredForForm(what, true); // (Send report waits for it: canSend)
        foreach (var k in new[] { "TextControlBackgroundFocused", "TextControlBackgroundPointerOver", "TextControlBorderBrushFocused", "TextControlBorderBrushPointerOver" }) what.Resources[k] = clear;
        what.Resources["TextControlBorderThemeThicknessFocused"] = new Thickness(0);
        AutomationProperties.SetName(what, T("What happened?"));

        // the tray: the logs (always), each ticked capture with its × and Add capture; a line when it all passes 24 MB
        var tray = new WrapPanel { Spacing = Design.Space.X2 };
        var over = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2, Visibility = Visibility.Collapsed };
        var overText = new TextBlock { FontSize = Design.TextSize.Small, Foreground = Res("ApexWarningBrush"), TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        over.Children.Add(Lucide.Icon("triangle-alert", Design.Size.IconSmall, Res("ApexWarningBrush")));
        over.Children.Add(overText);
        var trayBox = new StackPanel { Spacing = Design.Space.X3, Padding = new Thickness(Design.Space.X3), Children = { tray, over } };
        var compose = new Border
        {
            CornerRadius = new CornerRadius(Design.Radius.Card), BorderThickness = new Thickness(1), BorderBrush = Res("ApexInputBorderBrush"), Background = Res("TextControlBackground"),
            Child = new StackPanel { Children = { what, new Border { Height = 1, Background = Res("ApexCardBorderBrush") }, trayBox } },
        };
        // (the field's focus is the composer's: its line all round, the accent along the bottom, as every text field)
        what.GotFocus += (_, _) => (compose.BorderBrush, compose.BorderThickness) = (Res("TextControlBorderBrushFocused"), new Thickness(1, 1, 1, 2));
        what.LostFocus += (_, _) => (compose.BorderBrush, compose.BorderThickness) = (Res("ApexInputBorderBrush"), new Thickness(1));
        form.Children.Add(compose);

        List<SendLogs.Item> kept = [], dropped = [];
        Action<bool>? canSend = null;
        var tooBig = captures.Where(c => c.Size > SendLogs.CapBytes).ToHashSet(); // (one capture past the limit can never go)
        var room = new TextBlock { FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center };
        var logsList = new StackPanel { Spacing = Design.Space.X1 };

        // a capture's picture, small (a black one, as from a load screen, shows its kind's icon instead)
        FrameworkElement Picture(GameCapture c, double w, double h)
        {
            var frame = new Border { Width = w, Height = h, CornerRadius = new CornerRadius(Design.Radius.Tag), Background = Res("ApexTileBrush") };
            var mark = Lucide.Icon(CaptureIcon(c.Kind), Design.Size.IconSmall);
            (mark.HorizontalAlignment, mark.VerticalAlignment) = (HorizontalAlignment.Center, VerticalAlignment.Center);
            if (c.Shot is not { } shot) { frame.Child = mark; return frame; }
            frame.Child = new Image { Stretch = Stretch.UniformToFill, Source = new BitmapImage(new Uri(shot)) { DecodePixelWidth = (int)(w * 2) } };
            _ = MostlyBlack(shot).ContinueWith(t => { if (t.Result) DispatcherQueue.TryEnqueue(() => frame.Child = mark); }, TaskScheduler.Default);
            return frame;
        }
        string Title(GameCapture c) => c.Title.Length > 0 ? c.Title : CaptureKind(c.Kind);

        // an attachment: its picture or icon, its name, and × when it can be taken off
        Border Attachment(FrameworkElement lead, string text, Action? remove)
        {
            var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2 };
            lead.VerticalAlignment = VerticalAlignment.Center;
            row.Children.Add(lead);
            row.Children.Add(new TextBlock { Text = text, FontSize = Design.TextSize.Small, MaxWidth = 200, TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center });
            if (remove is not null)
            {
                var x = Design.Parts.Icon("x", T("Remove {0}", text), Design.Size.IconSmall + Design.Space.X2, Res("ApexMutedBrush"));
                x.Click += (_, _) => remove();
                row.Children.Add(x);
            }
            return new Border
            {
                Child = row, Height = Design.Size.ControlSmall, CornerRadius = new CornerRadius(Design.Radius.Control), BorderThickness = new Thickness(1),
                BorderBrush = Res("ApexCardBorderBrush"), Background = Res("ApexCardBrush"), Padding = new Thickness(Design.Space.X1, 0, remove is null ? Design.Space.X3 : Design.Space.X1, 0),
            };
        }

        // the logs: what always goes, the folders one click away
        var logsTitle = new TextBlock { FontSize = Design.TextSize.Small, VerticalAlignment = VerticalAlignment.Center };
        var logsLead = new Border { Width = 24, Height = 24, CornerRadius = new CornerRadius(Design.Radius.Tag), Background = Res("ApexTileBrush"),
            Child = Lucide.Icon(crash is not null ? "triangle-alert" : "file-text", Design.Size.IconSmall, crash is not null ? Res("ApexWarningBrush") : null) };
        ((FrameworkElement)logsLead.Child).HorizontalAlignment = HorizontalAlignment.Center;
        ((FrameworkElement)logsLead.Child).VerticalAlignment = VerticalAlignment.Center;
        var logsChip = new Button
        {
            Content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2, Children = { logsLead, logsTitle } },
            Height = Design.Size.ControlSmall, Padding = new Thickness(Design.Space.X1, 0, Design.Space.X3, 0), CornerRadius = new CornerRadius(Design.Radius.Control),
            Background = Res("ApexCardBrush"), BorderBrush = Res("ApexCardBorderBrush"),
            Flyout = new Flyout { FlyoutPresenterStyle = Design.Parts.Pop(320), Content = Design.Parts.PopCard(new StackPanel { Width = 320, Padding = new Thickness(Design.Space.X4), Spacing = Design.Space.X3,
                Children = { Note(T("Always sent · names hidden, no saves or mods")), logsList } }) },
        };
        AutomationProperties.SetName(logsChip, T("Always sent"));
        HandCursor.On(logsChip);

        // Add capture: the dialog turns into the list of captures, newest first by day; Done brings the report back with them
        var list = new StackPanel();
        var addWords = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2,
            Children = { Lucide.Icon("plus", Design.Size.IconSmall, Res("ApexAccentTextBrush")), new TextBlock { Text = T("Add capture"), FontSize = Design.TextSize.Small, Foreground = Res("ApexAccentTextBrush"), VerticalAlignment = VerticalAlignment.Center } } };
        var add = Design.Parts.Ghost(new Button { Content = addWords, Height = Design.Size.ControlSmall, Padding = new Thickness(Design.Space.X2, 0, Design.Space.X3, 0), CornerRadius = new CornerRadius(Design.Radius.Control) });
        var head = new Grid();
        head.ColumnDefinitions.Add(new ColumnDefinition());
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        head.Children.Add(Muted(T("Captures from the last days")));
        Grid.SetColumn(room, 1);
        head.Children.Add(room);
        var picker = new StackPanel { Spacing = Design.Space.SectionToBody, Visibility = Visibility.Collapsed, Children =
        {
            head,
            new Border { Child = list, CornerRadius = new CornerRadius(Design.Radius.Card), BorderThickness = new Thickness(1), BorderBrush = Res("ApexCardBorderBrush"),
                Background = Res("ApexCardBrush"), Padding = new Thickness(0, 0, 0, Design.Space.X2) },
        } };
        body.Children.Add(picker);
        HandCursor.On(add);
        AutomationProperties.SetName(add, T("Add capture"));

        void Fit()
        {
            var picked = ticked.Sum(c => c.Size);
            var too = picked > SendLogs.CapBytes;
            // (captures past the limit cannot go anyway: the logs are counted as without them, not as none)
            (kept, dropped) = SendLogs.Fit(items, too ? SendLogs.CapBytes : SendLogs.CapBytes - picked);
            var total = picked + kept.Sum(i => Math.Min(i.Size, SendLogs.TextTail));
            room.Text = T("{0} of 24 MB", ModRow.SizeText(total));
            (overText.Text, over.Visibility) = (T("{0} with the logs. Remove a capture to send, the limit is 24 MB", ModRow.SizeText(total)), too ? Visibility.Visible : Visibility.Collapsed);
            logsTitle.Text = crash is null ? (kept.Count == 1 ? T("1 log") : T("{0} logs", kept.Count)) : kept.Count == 1 ? T("The crash and 1 log") : T("The crash and {0} logs", kept.Count);
            // (one line per folder of the zip, not one per file: there can be hundreds)
            logsList.Children.Clear();
            foreach (var grp in kept.GroupBy(i => i.Name[..Math.Max(0, i.Name.LastIndexOf('/'))]).OrderByDescending(x => x.Count()))
            {
                var n = grp.Count();
                var f = Muted($"{grp.Key} · {(n == 1 ? T("1 log") : T("{0} logs", n))} · {ModRow.SizeText(grp.Sum(i => Math.Min(i.Size, SendLogs.TextTail)))}");
                f.TextTrimming = TextTrimming.CharacterEllipsis;
                logsList.Children.Add(f);
            }
            if (dropped.Count > 0) logsList.Children.Add(Note(T("{0} older files are left out to stay under 24 MB.", dropped.Count)));
            // (the attachments between the logs and Add capture are built again; Add capture stays, or its open menu would close)
            if (tray.Children.Count == 0) { tray.Children.Add(logsChip); tray.Children.Add(add); }
            while (tray.Children.Count > 2) tray.Children.RemoveAt(1);
            foreach (var c in ticked.OrderBy(c => c.When))
                tray.Children.Insert(1, Attachment(Picture(c, 24, 24), Title(c), () => { ticked.Remove(c); Fit(); Menu(); }));
            canSend?.Invoke(!too);
        }

        // the list of captures, by day; the ticked ones on the selected fill
        var shown = 8;
        void Menu()
        {
            list.Children.Clear();
            string? day = null;
            foreach (var c in captures.Take(shown))
            {
                var d = Day(c.When);
                if (d != day) { day = d; list.Children.Add(new TextBlock { Text = d, FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), Margin = new Thickness(Design.Space.X4, Design.Space.X3, Design.Space.X4, Design.Space.X1) }); }
                var on = ticked.Contains(c);
                var big = tooBig.Contains(c);
                // (a check box whose content is the whole row: the row ticks, with the keyboard too, and a screen reader hears it)
                var g = new Grid { ColumnSpacing = Design.Space.X3 };
                foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
                var pic = Picture(c, 56, 36);
                pic.VerticalAlignment = VerticalAlignment.Center;
                g.Children.Add(pic);
                var name = new TextBlock { Text = Title(c), FontSize = Design.TextSize.Small, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
                var line = new TextBlock { Text = big ? $"{CaptureKind(c.Kind)} · {T("Too large to send")}" : $"{CaptureKind(c.Kind)} · {c.When.ToString("t", LangCulture())}",
                    FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis };
                var words = new StackPanel { Spacing = 1, VerticalAlignment = VerticalAlignment.Center, Children = { name, line } };
                Grid.SetColumn(words, 1);
                g.Children.Add(words);
                var weight = new TextBlock { Text = ModRow.SizeText(c.Size), FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center };
                Grid.SetColumn(weight, 2);
                g.Children.Add(weight);
                var tick = new CheckBox { Content = g, IsChecked = on, IsEnabled = !big, MinWidth = 0, HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch,
                    VerticalContentAlignment = VerticalAlignment.Center, Padding = new Thickness(Design.Space.X3, 0, 0, 0) };
                AutomationProperties.SetName(tick, Title(c));
                var row = new Border { Child = tick, Background = on ? Res("ApexSelectedBrush") : clear, Opacity = big ? 0.45 : 1, MinHeight = 56,
                    Padding = new Thickness(Design.Space.X4, Design.Space.X2, Design.Space.X4, Design.Space.X2) };
                if (!big)
                {
                    HandCursor.On(row);
                    row.PointerEntered += (_, _) => { if (!ticked.Contains(c)) row.Background = Res("ApexHoverBrush"); };
                    row.PointerExited += (_, _) => row.Background = ticked.Contains(c) ? Res("ApexSelectedBrush") : clear;
                    void Toggled() { if (tick.IsChecked == true) ticked.Add(c); else ticked.Remove(c); Fit(); row.Background = tick.IsChecked == true ? Res("ApexSelectedBrush") : clear; }
                    tick.Checked += (_, _) => Toggled();
                    tick.Unchecked += (_, _) => Toggled();
                    tick.Tapped += (_, e) => e.Handled = true;
                    row.Tapped += (_, _) => tick.IsChecked = tick.IsChecked != true; // (the row's own edge ticks too)
                }
                list.Children.Add(row);
            }
            if (captures.Count > shown)
            {
                var more = SmallLink(captures.Count - shown == 1 ? T("Show 1 older capture") : T("Show {0} older captures", captures.Count - shown), () => { shown = captures.Count; Menu(); return Task.CompletedTask; });
                more.Margin = new Thickness(Design.Space.X3, Design.Space.X2, Design.Space.X3, 0);
                list.Children.Add(more);
            }
            if (captures.Count == 0) list.Children.Add(new TextBlock { Text = T("No captures yet"), FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), Margin = new Thickness(Design.Space.X4, Design.Space.X3, Design.Space.X4, Design.Space.X3) });
        }
        Menu();

        var deleteSent = new CheckBox { Content = T("Delete what was sent from this PC once it arrives"), IsChecked = _settings.ReportsDeleteSent, MinWidth = 0 };
        deleteSent.Click += (_, _) => { _settings.ReportsDeleteSent = deleteSent.IsChecked == true; _settings.Save(); };
        ToolTipService.SetToolTip(deleteSent, T("The captures and the crash and error files go to the Recycle Bin. Settings and the logs in use stay."));
        form.Children.Add(deleteSent);

        // who sends it, and how it all works: where it goes over the account (with Sign out), the help link on the right;
        // each line cut short rather than running into the link
        var account = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center };
        static TextBlock Short(string text) { var m = Muted(text); (m.TextTrimming, m.VerticalAlignment) = (TextTrimming.CharacterEllipsis, VerticalAlignment.Center); return m; }
        void Account()
        {
            account.Children.Clear();
            account.Children.Add(Short(culprit is not null ? T("Goes to {0}", ReportTarget(culprit)) : T("Goes to Apex Radiance first")));
            if (session is { } s)
            {
                var who = new Grid { ColumnSpacing = Design.Space.X2 };
                who.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                who.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                var name = Short(T("Sent as {0} ({1})", s.User.Name, s.User.Provider == "github" ? "GitHub" : "Discord"));
                ToolTipService.SetToolTip(name, name.Text);
                who.Children.Add(name);
                var leave = SmallLink(T("Sign out"), async () => { await Relay.SignOut(s.Token); RelaySessionStore.Clear(); session = null; Account(); });
                leave.VerticalAlignment = VerticalAlignment.Center;
                Grid.SetColumn(leave, 1);
                who.Children.Add(leave);
                // (the name takes only its own width, so Sign out sits right after it)
                who.HorizontalAlignment = HorizontalAlignment.Left;
                account.Children.Add(who);
            }
        }
        Account();
        var howTo = false;
        var foot = new Grid { ColumnSpacing = Design.Space.X4 };
        foot.ColumnDefinitions.Add(new ColumnDefinition());
        foot.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        foot.Children.Add(account);
        var how = SmallLink(T("How reports work"), () => { howTo = true; _dialog?.Hide(); return Task.CompletedTask; });
        how.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(how, 1);
        foot.Children.Add(how);
        form.Children.Add(foot);

        // while it sends: one card with what it is doing and a bar under it; the human check shows under the card
        var status = new StackPanel { Spacing = Design.Space.HeadToBody, Visibility = Visibility.Collapsed };
        var statusText = Note("");
        var sending = new Grid { ColumnSpacing = Design.Space.IconToText, RowSpacing = Design.Space.CardPad };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star) }) sending.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        sending.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        sending.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        sending.Children.Add(Design.IconTile.Of("upload"));
        var sendingWords = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center,
            Children = { new TextBlock { Text = T("Sending your report"), FontSize = Design.TextSize.Body, FontWeight = FontWeights.SemiBold }, statusText } };
        Grid.SetColumn(sendingWords, 1);
        sending.Children.Add(sendingWords);
        // (the bar across the card, with how much has gone on its right once the upload starts)
        var bar = new ProgressBar { IsIndeterminate = true, VerticalAlignment = VerticalAlignment.Center };
        var upSize = Muted("");
        (upSize.VerticalAlignment, upSize.Visibility) = (VerticalAlignment.Center, Visibility.Collapsed);
        var barRow = new Grid { ColumnSpacing = Design.Space.X3 };
        barRow.ColumnDefinitions.Add(new ColumnDefinition());
        barRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        barRow.Children.Add(bar);
        Grid.SetColumn(upSize, 1);
        barRow.Children.Add(upSize);
        Grid.SetRow(barRow, 1);
        Grid.SetColumnSpan(barRow, 2);
        sending.Children.Add(barRow);
        var check = new Border { HorizontalAlignment = HorizontalAlignment.Stretch, Visibility = Visibility.Collapsed }; // (shown with the check: no empty gap under the card)
        status.Children.Add(Design.Parts.Card(sending, new Thickness(Design.Space.CardPad)));
        status.Children.Add(check);
        body.Children.Add(status);

        // the first send on this PC: what the report server reads and keeps, and which account signs in (Continue opens the
        // sign-in window, SignInWindow)
        var notice = new StackPanel { Spacing = Design.Space.HeadToBody, Visibility = Visibility.Collapsed };
        notice.Children.Add(Note(T("Once on this PC. It keeps the report server free of spam.")));
        var facts = new StackPanel();
        facts.Children.Add(Row("user", T("Your public name and id"), T("Never your email, friends or servers"), null));
        facts.Children.Add(Row("lock", T("Logs and captures stay private"), T("Only the developers can open them, for 30 days"), null));
        facts.Children.Add(Row("globe", T("The title and your note are public"), T("They open a GitHub issue under your name"), null));
        foreach (var f in facts.Children.OfType<Border>()) f.IsHitTestVisible = false; // (what is kept, not something to click: no hover)
        // (the section's head as the form's "What goes with it": its name, and the privacy notice on the right)
        var factsHead = new Grid();
        factsHead.ColumnDefinitions.Add(new ColumnDefinition());
        factsHead.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        factsHead.Children.Add(Design.Parts.Heading(T("What the report server keeps")));
        var privacy = SmallLink(T("Privacy notice"), () => { OpenShell(Relay.BaseUrl + "/privacy", null); return Task.CompletedTask; });
        Grid.SetColumn(privacy, 1);
        factsHead.Children.Add(privacy);
        notice.Children.Add(Part(factsHead, facts));
        notice.Children.Add(Part(Design.Parts.Heading(T("Sign in with")),
            ChoiceList([("brand:discord", "Discord", T("Most players have it")), ("brand:github", "GitHub", T("If you report bugs on GitHub"))], provider == "github" ? 1 : 0,
                k => provider = k == 1 ? "github" : "discord")));
        body.Children.Add(notice);
        InfoBar? unfinished = null;
        var agreed = false; // (the notice was agreed in this dialog: Try again goes straight to the sign-in)

        var d = new ContentDialog
        {
            Tag = "bug", Title = T("Report a problem"), Content = DialogScroll(body, 900), PrimaryButtonText = T("Send report"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
        };
        d.Opened += (_, _) => what.Focus(FocusState.Programmatic);
        CancellationTokenSource? cts = null;
        var stage = 0; // 0 form, 1 sending, 2 sent, 3 failed, 4 the sign-in notice, 5 choosing captures
        // (a report says what happened: Send report waits for the field, besides the 24 MB limit)
        var sizeOk = true;
        canSend = ok => { sizeOk = ok; d.IsPrimaryButtonEnabled = (ok && SendLogs.Described(what.Text)) || stage == 5; };
        what.TextChanged += (_, _) => { if (stage == 0) canSend(sizeOk); };
        Fit();
        // the captures' own view: Done keeps the ticks, Cancel and Esc put back the ones there were
        HashSet<GameCapture> before = [];
        void Pick(bool on)
        {
            stage = on ? 5 : 0;
            (form.Visibility, picker.Visibility) = on ? (Visibility.Collapsed, Visibility.Visible) : (Visibility.Visible, Visibility.Collapsed);
            d.Tag = on ? "images" : "bug";
            (d.Title, d.PrimaryButtonText) = on ? (T("Choose captures"), T("Done")) : (T("Report a problem"), unfinished?.IsOpen == true ? T("Try again") : T("Send report"));
            if (on) before = [.. ticked];
            Fit();
            (d.Content as ScrollViewer)?.ChangeView(null, 0, null, true);
        }
        void Unpick() { ticked.Clear(); ticked.UnionWith(before); Menu(); Pick(false); }
        add.Click += (_, _) => Pick(true);
        d.Closing += (_, a) => { if (stage == 5 && a.Result == ContentDialogResult.None && !_replacingDialog) { a.Cancel = true; Unpick(); } };
        string? zip = null, info = null, issue = null;
        var repo = Releases.Apex;
        d.CloseButtonClick += (_, a) => { if (stage == 5) { a.Cancel = true; Unpick(); return; } cts?.Cancel(); };
        d.PrimaryButtonClick += async (_, a) =>
        {
            if (stage == 5) { a.Cancel = true; Pick(false); return; }       // (Done: back to the report, with the captures)
            if (stage == 2) { return; }                                     // (See your reports: the dialog closes, below)
            if (stage == 3) { if (zip is not null && info is not null) SendLogsFallback.Run(repo, zip, info, OpenShell); return; }
            a.Cancel = true;
            if (stage == 0 && session is null && !agreed)
            {
                stage = 4;
                (form.Visibility, notice.Visibility) = (Visibility.Collapsed, Visibility.Visible);
                d.Tag = "shield-check";
                (d.Title, d.PrimaryButtonText) = (T("Sign in to send reports"), T("Continue"));
                return;
            }
            agreed |= stage == 4;
            // (no deferral: the dialog stays open because the click was cancelled above, and Cancel keeps working while it sends)
            stage = 1;
            if (d.Title as string != T("Report a problem")) { d.Tag = "bug"; d.Title = T("Report a problem"); }
            if (unfinished is not null) unfinished.IsOpen = false;
            (form.Visibility, notice.Visibility, status.Visibility) = (Visibility.Collapsed, Visibility.Collapsed, Visibility.Visible); // (the form gives way to the progress, so it is never under the fold)
            (d.IsPrimaryButtonEnabled, d.PrimaryButtonText) = (false, T("Sending…"));
            statusText.Text = T("Packing the logs and captures");
            cts = new CancellationTokenSource();
            // (the crash's own culprit when there is one, else "unsure", which the relay files in Apex Radiance's repository with
            // its own "not sure" line and label)
            var targetKey = culprit ?? "unsure";
            repo = targetKey == "modernization" ? Releases.Modernization : Releases.Apex;
            var title = TitleOf(what.Text, ticked);
            try
            {
                var gpu = await Task.Run(() => Gpu.Vulkan().Card);
                info = $"Apex Radiance: {_state?.ApexVersion ?? "not installed"}\nApex Launcher: {App.Version}\nSims 3 Modernization: {(Known(Components.Modernization) is { Length: > 0 } m ? m : "not installed")}\nWindows: {Environment.OSVersion.Version}\nGPU: {gpu ?? "unknown"}";
                var report = info + (what.Text.Trim().Length > 0 ? "\n\n## What happened\n\n" + what.Text.Trim() : "")
                    + (ticked.Count > 0 ? "\n\n## Captures\n\n" + string.Join("\n", ticked.OrderByDescending(c => c.When).Select(c => $"- {(c.Title.Length > 0 ? c.Title : c.Kind)} ({c.Kind})")) : "");
                var picked = ticked.OrderByDescending(c => c.When).ToList();
                zip = await Task.Run(() => SendLogs.Zip(Path.Combine(docs, "ApexReports"), kept, dropped, info, picked));
                var total = new FileInfo(zip).Length;
                (bar.IsIndeterminate, upSize.Visibility) = (true, Visibility.Collapsed);
                var upload = new Progress<long>(n =>
                {
                    // (all sent, the server still opens the issue: a moving bar and words, so it never looks stuck at 100%)
                    if (n >= total) { (bar.IsIndeterminate, upSize.Visibility) = (true, Visibility.Collapsed); statusText.Text = T("Opening the report on GitHub"); return; }
                    (bar.IsIndeterminate, bar.Maximum, bar.Value) = (false, total, n);
                    statusText.Text = T("Sending {0}", ModRow.SizeText(total)); // (again after a human check sends it a second time)
                    (upSize.Text, upSize.Visibility) = ((n * 100 / Math.Max(total, 1)).ToString(LangCulture()) + "%", Visibility.Visible);
                });
                var (r, why) = await Deliver(session, provider, targetKey, SendLogs.Scrub(title), SendLogs.Scrub(report) + "\n", zip, statusText, check, s => session = s, upload, cts.Token);
                var closed = cts.IsCancellationRequested; // (Cancel or Esc while it sent: the dialog is gone)
                if (r is null && closed) { Forget(); return; }
                if (r is { } done)
                {
                    stage = 2;
                    issue = done.IssueUrl;
                    // (the server has the report: what follows is this PC's bookkeeping, and its failure is no failed send)
                    (int, int, long) gone = default;
                    try
                    {
                        if (!done.Duplicate)
                        {
                            SentReports.Add(new SentReport { Id = done.ReportId, Title = title, Target = targetKey, Sent = DateTime.UtcNow, IssueUrl = done.IssueUrl, Captures = picked.Count, Logs = kept.Count });
                            _reports = null;
                        }
                        if (_settings.ReportsDeleteSent) gone = await Task.Run(() => SendLogs.RecycleSent(picked, kept, ModLibrary.RecycleQuiet));
                    }
                    catch (Exception e) { App.Log(e); }
                    Forget();
                    if (closed) { ReportsChanged(); return; } // (sent, but the dialog was closed meanwhile: Health still learns of it)
                    Sent(done, title, picked.Count, kept.Count, gone);
                }
                // (the sign-in window closed or timed out, or a send that can work a moment later: the report stays as the
                // player left it, to send again)
                else if (why == SignInUnfinished) Again(InfoBarSeverity.Warning, T("Sign-in was not finished"), T("Your report is still here. Sign in to send it."));
                else if (why?.StartsWith(Retryable) == true) Again(InfoBarSeverity.Error, T("Could not send"), why[Retryable.Length..]);
                else Failed(why ?? T("Something went wrong. The report was saved on this PC."));
            }
            catch (Exception e)
            {
                if (cts.IsCancellationRequested) { Forget(); return; }
                App.Log(e);
                Failed(T("Something went wrong. The report was saved on this PC."));
            }
        };

        // the zip of this try, gone: the next try packs again
        void Forget()
        {
            if (zip is not null) try { File.Delete(zip); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            zip = null;
        }
        // back to the report as it was, with a note on top and Try again
        void Again(InfoBarSeverity severity, string title, string message)
        {
            Forget();
            stage = 0;
            (form.Visibility, status.Visibility) = (Visibility.Visible, Visibility.Collapsed);
            (d.PrimaryButtonText, d.IsPrimaryButtonEnabled) = (T("Try again"), true);
            d.PrimaryButtonStyle = (Style)Application.Current.Resources["AccentButtonStyle"]; // (the accent back: the template drops it once the button was off while sending)
            if (unfinished is null)
            {
                unfinished = new InfoBar { IsClosable = false };
                form.Children.Insert(0, unfinished);
            }
            (unfinished.Severity, unfinished.Title, unfinished.Message, unfinished.IsOpen) = (severity, title, message, true);
        }

        void Sent(ReportDone done, string title, int caps, int logs, (int Captures, int Files, long Bytes) gone)
        {
            d.Tag = "circle-check";
            d.Title = done.Duplicate ? T("Already reported") : T("Report sent");
            body.Children.Clear();
            body.Children.Add(Design.Dialogs.Words(done.Duplicate ? T("This report was already sent. Report {0} is the existing one.", done.ReportId)
                : T("Thank you. Health shows when a developer looks at it or answers.")));
            // (one card on its own: as far from its edges on every side, CardPad)
            var sg = new Grid { ColumnSpacing = Design.Space.IconToText };
            foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) sg.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
            sg.Children.Add(IconTile("check", ((SolidColorBrush)Res("ApexSuccessBrush")).Color));
            var sw = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center };
            sw.Children.Add(new TextBlock { Text = title, FontSize = Design.TextSize.Body, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
            sw.Children.Add(Muted($"{done.ReportId} · " + (caps == 1 ? T("1 capture") : T("{0} captures", caps)) + ", " + (logs == 1 ? T("1 log") : T("{0} logs", logs))));
            Grid.SetColumn(sw, 1);
            sg.Children.Add(sw);
            if (Uri.TryCreate(done.IssueUrl, UriKind.Absolute, out var u) && u.Scheme == "https")
            {
                var go = Button(T("Open on GitHub"), () => OpenShell(u.AbsoluteUri, null));
                go.Content = Labeled("external-link", T("Open on GitHub"));
                go.VerticalAlignment = VerticalAlignment.Center;
                Grid.SetColumn(go, 2);
                sg.Children.Add(go);
            }
            body.Children.Add(Design.Parts.Card(sg, new Thickness(Design.Space.CardPad)));
            if (gone.Captures + gone.Files > 0)
            {
                var what = new List<string>();
                if (gone.Captures > 0) what.Add(gone.Captures == 1 ? T("1 capture") : T("{0} captures", gone.Captures));
                if (gone.Files > 0) what.Add(gone.Files == 1 ? T("1 crash or error file") : T("{0} crash and error files", gone.Files));
                var m = Muted(T("Moved to the Recycle Bin: {0} ({1}). Your settings and the logs in use stay.", string.Join(", ", what), ModRow.SizeText(gone.Bytes)));
                m.TextWrapping = TextWrapping.Wrap;
                body.Children.Add(m);
            }
            // (an existing report is not added to Your reports: Open on GitHub above is the way to it)
            (d.PrimaryButtonText, d.IsPrimaryButtonEnabled, d.CloseButtonText) = (done.Duplicate ? "" : T("See your reports"), !done.Duplicate, T("Close"));
            d.PrimaryButtonStyle = (Style)Application.Current.Resources["AccentButtonStyle"]; // (the accent back on the button that goes on: the template drops it once the button was off while sending)
        }

        void Failed(string why)
        {
            stage = 3;
            d.Tag = "!circle-alert";
            d.Title = T("Could not send");
            body.Children.Clear();
            body.Children.Add(new InfoBar { Severity = InfoBarSeverity.Error, IsOpen = true, IsClosable = false, Message = why });
            if (zip is not null)
                body.Children.Add(Note(T("Your report was saved as {0}. You can send it on GitHub instead: your browser opens a new issue, drag the zip into it.", Path.GetFileName(zip)))); // (the name only: Explorer opens on it with the issue)
            (d.PrimaryButtonText, d.IsPrimaryButtonEnabled, d.CloseButtonText) = (zip is null ? "" : T("Open GitHub issue"), zip is not null, T("Close"));
            d.PrimaryButtonStyle = (Style)Application.Current.Resources["AccentButtonStyle"];
        }

        var result = await ShowDialog(d);
        cts?.Cancel();
        // (the help, then the report again as it was)
        if (howTo)
        {
            var (again, keep) = (what.Text, ticked.Select(c => c.Dir).ToHashSet(StringComparer.OrdinalIgnoreCase));
            try { await ReportsHelp(); } catch (Exception e) { App.Log(e); }
            await SendLogsDialog(again, keep);
            return;
        }
        if (stage == 2)
        {
            ReportsChanged();
            if (result == ContentDialogResult.Primary) OpenReports();
        }
    }

    // a picture whose pixels are nearly all black (read at 8 by 8): false when it cannot be read
    static async Task<bool> MostlyBlack(string path)
    {
        try
        {
            var file = await Windows.Storage.StorageFile.GetFileFromPathAsync(path);
            using var stream = await file.OpenReadAsync();
            var decoder = await Windows.Graphics.Imaging.BitmapDecoder.CreateAsync(stream);
            var data = await decoder.GetPixelDataAsync(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8, Windows.Graphics.Imaging.BitmapAlphaMode.Ignore,
                new Windows.Graphics.Imaging.BitmapTransform { ScaledWidth = 8, ScaledHeight = 8 }, Windows.Graphics.Imaging.ExifOrientationMode.IgnoreExifOrientation,
                Windows.Graphics.Imaging.ColorManagementMode.DoNotColorManage);
            var px = data.DetachPixelData();
            long sum = 0;
            for (int i = 0; i + 2 < px.Length; i += 4) sum += px[i] + px[i + 1] + px[i + 2];
            return sum / Math.Max(1, px.Length / 4 * 3) < 10;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException or System.Runtime.InteropServices.COMException) { return false; }
    }

    // the report's title: the first line the player wrote, or the newest ticked capture's title
    static string TitleOf(string what, IEnumerable<GameCapture> ticked)
    {
        var first = what.Replace("\r", "").Split('\n').Select(l => l.Trim()).FirstOrDefault(l => l.Length > 0);
        var t = first ?? ticked.OrderByDescending(c => c.When).Select(c => c.Title).FirstOrDefault(x => x.Length > 0) ?? "Problem report";
        return t.Length > 80 ? t[..80].TrimEnd() + "…" : t;
    }

    static HyperlinkButton SmallLink(string text, Func<Task> click)
    {
        var l = new HyperlinkButton { Content = text, Padding = new Thickness(0), FontSize = Design.TextSize.Small, VerticalAlignment = VerticalAlignment.Center };
        l.Click += async (_, _) => await click();
        return l;
    }

    // a wait in words: "5 min", "1 h", "1 h 30 min" (rounded up to the minute)
    static string Wait(int seconds)
    {
        var minutes = Math.Max(1, (seconds + 59) / 60);
        var (h, m) = (minutes / 60, minutes % 60);
        return h == 0 ? T("{0} min", m) : m == 0 ? T("{0} h", h) : T("{0} h", h) + " " + T("{0} min", m);
    }

    const string SignInUnfinished = "\u0001sign-in";

    // signs in if needed (in a window of the launcher, SignInWindow; the browser when WebView2 is missing), then sends; the
    // human check opens inside the same dialog. A sign-in window the player closed returns SignInUnfinished.
    // a failure that can work a moment later (the network, the server busy, an upload cut, the check failed): Deliver's message
    // starts with it, and the dialog goes back to the report with Try again
    const string Retryable = "\u0002";
    static bool CanRetry(RelayError e) => e is RelayError.Network or RelayError.UploadFailed or RelayError.IssueFailed or RelayError.Capacity or RelayError.CaptchaFailed;

    async Task<(ReportDone? Done, string? Why)> Deliver(RelaySession? session, string provider, string target, string title, string body, string zip,
        TextBlock status, Border check, Action<RelaySession> signedIn, IProgress<long> sent, CancellationToken ct)
    {
        var relay = Relay;
        string Msg<TR>(RelayResult<TR> r) => T(RelayText.For(r.Error), Wait(r.RetryAfterS));
        if (session is null)
        {
            status.Text = T("Finish signing in in the window that opened. This continues by itself.");
            var start = await relay.Start(provider, ct);
            if (!start.Ok) return (null, Msg(start));
            // (only a web page: an address from the server is never run as a file or program)
            if (!Uri.TryCreate(start.Value!.LoginUrl, UriKind.Absolute, out var login) || login.Scheme != Uri.UriSchemeHttps) return (null, T("The server returned an unexpected answer."));
            using var wait = CancellationTokenSource.CreateLinkedTokenSource(ct);
            wait.CancelAfter(TimeSpan.FromMinutes(5));
            SignInWindow? win = new SignInWindow(provider, relay.BaseUrl);
            win.Closed += (s, _) => { if (((SignInWindow)s).UserClosed) wait.Cancel(); };
            if (!await win.Show(this, login))
            {
                win = null;
                status.Text = T("Finish signing in in your browser. This continues by itself.");
                OpenShell(login.AbsoluteUri, null);
            }
            RelayResult<RelaySession> r;
            try { r = await relay.WaitLogin(start.Value, wait.Token); }
            finally { if (win is { UserClosed: false }) win.CloseByCode(); }
            Activate();
            // (closed, or 5 minutes without an answer: back to the report, not an error about the network or an expired sign-in)
            if ((win?.UserClosed == true || wait.IsCancellationRequested) && !ct.IsCancellationRequested) return (null, SignInUnfinished);
            if (!r.Ok) return (null, Msg(r));
            session = r.Value!;
            try { RelaySessionStore.Save(session); } // (not kept: the next report signs in again, this one still goes)
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or System.Security.Cryptography.CryptographicException) { App.Log(e); }
            signedIn(session);
        }
        status.Text = T("Sending {0}", ModRow.SizeText(new FileInfo(zip).Length));
        var done = await Captcha.Send(relay, new InlineCaptcha(check, status, relay.BaseUrl), session.Token, target, title, body, zip, ct, sent);
        if (done.Error == RelayError.LoginExpired) RelaySessionStore.Clear();
        return done.Ok ? (done.Value!, null) : (null, CanRetry(done.Error) ? Retryable + Msg(done) : Msg(done));
    }
}

// The human check inside the report's own dialog, with WebView2 (the Windows 11 runtime); no runtime = Unavailable, and the dialog
// offers the GitHub issue instead.
sealed class InlineCaptcha(Border host, TextBlock status, string relayBase) : ICaptcha
{
    public async Task<CaptchaOutcome> Solve(string pageUrl, bool retry, CancellationToken ct)
    {
        // (the Cloudflare check only, on the dialog's own background: SignInWindow.RelayPages)
        // (kept 1 high and see-through until the check itself is drawn: before that WebView2 is a blank block under the card,
        // and so is a loaded page whose Cloudflare frame has not appeared yet; shown anyway after 8 s)
        var wv = new WebView2 { Height = 1, Opacity = 0, HorizontalAlignment = HorizontalAlignment.Stretch, DefaultBackgroundColor = Microsoft.UI.Colors.Transparent };
        wv.NavigationCompleted += async (_, _) =>
        {
            for (var waited = 0; waited < 8000; waited += 150)
                try
                {
                    if (await wv.CoreWebView2.ExecuteScriptAsync("(() => { const f = document.querySelector('iframe'); return !!f && f.getBoundingClientRect().height > 20; })()") == "true") break;
                    await Task.Delay(150);
                }
                catch (Exception) { break; } // (the dialog closed meanwhile)
            (wv.Height, wv.Opacity) = (96, 1);
        };
        (host.Child, host.Visibility) = (wv, Visibility.Visible);
        var before = status.Text;
        status.Text = T(retry ? RelayText.For(RelayError.CaptchaFailed) : "One quick check before sending");
        try
        {
            await wv.EnsureCoreWebView2Async();
            wv.CoreWebView2.Profile.PreferredColorScheme = App.Light ? Microsoft.Web.WebView2.Core.CoreWebView2PreferredColorScheme.Light : Microsoft.Web.WebView2.Core.CoreWebView2PreferredColorScheme.Dark;
            await wv.CoreWebView2.AddScriptToExecuteOnDocumentCreatedAsync(SignInWindow.RelayPages(new Uri(relayBase).Host));
        }
        catch (Exception e) { App.Log(e); (host.Child, host.Visibility) = (null, Visibility.Collapsed); try { wv.Close(); } catch (Exception) { } return new(null, true); } // (runtime missing or broken)
        var tcs = new TaskCompletionSource<string?>();
        wv.WebMessageReceived += (_, e) =>
        {
            if (!Captcha.SameOrigin(relayBase, e.Source)) return;
            string? msg; try { msg = e.TryGetWebMessageAsString(); } catch (Exception) { msg = e.WebMessageAsJson; }
            if (Captcha.TokenFrom(msg) is { } t) tcs.TrySetResult(t);
        };
        wv.Source = new Uri(pageUrl);
        using var _r = ct.Register(() => tcs.TrySetResult(null));
        var token = await tcs.Task;
        (host.Child, host.Visibility) = (null, Visibility.Collapsed);
        status.Text = before;
        try { wv.Close(); } catch (Exception) { }
        return new(token);
    }
}
