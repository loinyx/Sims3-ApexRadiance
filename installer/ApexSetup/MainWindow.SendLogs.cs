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

    static string ReportTarget(string target) => target == "modernization" ? "Sims 3 Modernization" : "Apex Radiance";

    // a report's state in words, in its tone (Answered in the accent, Fixed in green)
    Run StateRun(string state) => new()
    {
        Text = ReportState(state), FontWeight = FontWeights.SemiBold,
        Foreground = Res(StateTone(state) switch { "Accent" => "ApexAccentTextBrush", "Success" => "ApexSuccessBrush", _ => "ApexSoftTextBrush" }),
    };

    // Health's row, a tile as the areas' are: the whole row opens the dialog, or Your reports once a report was sent; its line says
    // where the newest report is, with the accent's dot while something changed that the player has not seen
    Button ReportTile()
    {
        var last = SentNow.FirstOrDefault();
        var g = new Grid { ColumnSpacing = Design.Space.IconToText, Padding = new Thickness(Design.Space.RowPad, 0, Design.Space.RowPad, 0), Height = 72 };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        g.Children.Add(RowIcon("bug"));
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
        var words = new StackPanel { Spacing = Design.Space.TitleToSub / 2, VerticalAlignment = VerticalAlignment.Center, Children = { title, line } };
        Grid.SetColumn(words, 1);
        g.Children.Add(words);
        var go = Lucide.Icon("chevron-right", 14, Res("ApexMutedBrush"));
        go.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(go, 2);
        g.Children.Add(go);
        var b = TileButton(g);
        b.Click += (_, _) => { if (last is null) _ = SendLogsDialog(); else OpenReports(); };
        AutomationProperties.SetName(b, T("Report a problem") + (last is null ? "" : ", " + ReportState(last.State)));
        AutomationProperties.SetAutomationId(b, last is null ? "HealthSendLogs" : "HealthReports");
        return b;
    }

    // ---------- the page of reports ----------

    void HealthReports(StackPanel body)
    {
        var all = SentNow;
        var send = Button(T("Send report"), () => _ = SendLogsDialog(), accent: true);
        AutomationProperties.SetAutomationId(send, "HealthSendLogs");
        HealthHead(body, T("Your reports"), T("What happened to the reports you sent"), send);
        if (all.Any(r => r.Unread))
        {
            foreach (var r in all) r.Unread = false;
            try { SentReports.Store(all); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); }
            HealthBadgeNow();
        }
        var open = all.Where(r => !SentReports.Finished.Contains(r.State)).ToList();
        var done = all.Where(r => SentReports.Finished.Contains(r.State)).ToList();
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
                    r.Title, $"{ReportTarget(r.Target)} · {Day(r.Sent.ToLocalTime())} · {r.Id}", ends);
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

    // a report on its way: its title and where it went, its state, the four steps, a developer's reply, the issue
    Border ReportCard(SentReport r)
    {
        var s = new StackPanel { Spacing = Design.Space.HeadToBody };
        var head = new Grid { ColumnSpacing = Design.Space.X3 };
        head.ColumnDefinitions.Add(new ColumnDefinition());
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var words = new StackPanel { Spacing = Design.Space.TitleToSub, VerticalAlignment = VerticalAlignment.Center };
        words.Children.Add(new TextBlock { Text = r.Title, FontSize = Design.TextSize.Body, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
        words.Children.Add(new TextBlock { Text = $"{ReportTarget(r.Target)} · {Day(r.Sent.ToLocalTime(), hour: true)} · {r.Id}", FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
        head.Children.Add(words);
        if (IssueOf(r) is { } u)
        {
            var go = Button(r.State == "answered" ? T("Read and reply") : T("Open on GitHub"), () => OpenShell(u.AbsoluteUri, null));
            go.Content = Labeled("external-link", (string)go.Content);
            Grid.SetColumn(go, 1);
            head.Children.Add(go);
        }
        s.Children.Add(head);
        s.Children.Add(Steps(r.State));
        if (r.Reply is { Length: > 0 } reply)
        {
            var box = new StackPanel { Spacing = Design.Space.X1 };
            var who = new TextBlock { FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush") };
            who.Inlines.Add(new Run { Text = r.ReplyBy ?? "", FontWeight = FontWeights.SemiBold, Foreground = Res("TextFillColorPrimaryBrush") });
            if (r.ReplyAt is { } at) who.Inlines.Add(new Run { Text = " · " + Day(at.ToLocalTime(), hour: true) });
            box.Children.Add(who);
            box.Children.Add(new TextBlock { Text = reply, FontSize = Design.TextSize.Body, LineHeight = 22, Foreground = Res("ApexSoftTextBrush"), TextWrapping = TextWrapping.Wrap, MaxLines = 3, TextTrimming = TextTrimming.WordEllipsis });
            s.Children.Add(new Border { Child = box, Padding = new Thickness(Design.Space.X4), CornerRadius = new CornerRadius(Design.Radius.Tile), Background = Res("ApexPillBrush") });
        }
        var card = Glass(s);
        card.Padding = new Thickness(Design.Space.CardPad);
        return card;
    }

    // Sent, Seen, Answered, Fixed: a dot each, joined by a line, lit up to where the report is
    FrameworkElement Steps(string state)
    {
        string[] names = [T("Sent"), T("Seen"), T("Answered"), T("Fixed")];
        var at = state switch { "seen" => 1, "answered" => 2, _ => 0 };
        var g = new Grid();
        for (int i = 0; i < 4; i++)
        {
            g.ColumnDefinitions.Add(new ColumnDefinition());
            var lit = i <= at;
            var col = new Grid { RowSpacing = Design.Space.X2 };
            col.RowDefinitions.Add(new RowDefinition { Height = new GridLength(Design.Space.X3) });
            col.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var track = new Grid();
            track.ColumnDefinitions.Add(new ColumnDefinition());
            track.ColumnDefinitions.Add(new ColumnDefinition());
            if (i > 0) track.Children.Add(new Border { Height = 2, VerticalAlignment = VerticalAlignment.Center, Background = Res(lit ? "ApexAccentBrush" : "ApexInputBorderHoverBrush") });
            if (i < 3) { var right = new Border { Height = 2, VerticalAlignment = VerticalAlignment.Center, Background = Res(i < at ? "ApexAccentBrush" : "ApexInputBorderHoverBrush") }; Grid.SetColumn(right, 1); track.Children.Add(right); }
            var size = i == at ? Design.Space.X3 : Design.Space.X2 + 2;
            var dot = new Border { Width = size, Height = size, CornerRadius = new CornerRadius(size / 2), HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center,
                Background = Res(lit ? "ApexAccentBrush" : "ApexCardBrush"), BorderBrush = Res(lit ? "ApexAccentBrush" : "ApexInputBorderHoverBrush"), BorderThickness = new Thickness(lit ? 0 : 1.5) };
            Grid.SetColumnSpan(dot, 2);
            track.Children.Add(dot);
            col.Children.Add(track);
            var label = new TextBlock { Text = names[i], FontSize = Design.TextSize.Caption, HorizontalAlignment = HorizontalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis,
                Foreground = Res(i == at ? "TextFillColorPrimaryBrush" : lit ? "ApexSoftTextBrush" : "ApexMutedBrush"), FontWeight = i == at ? FontWeights.SemiBold : FontWeights.Normal };
            Grid.SetRow(label, 1);
            col.Children.Add(label);
            Grid.SetColumn(col, i);
            g.Children.Add(col);
        }
        AutomationProperties.SetName(g, names[at]);
        return g;
    }

    // ---------- the dialog ----------

    static string CaptureIcon(string kind) => kind switch
    {
        "Recording" => "film", "Light capture" => "lightbulb", "Lighting snapshot" => "sun", "Session" => "layers", _ => "file-text",
    };

    static string CaptureKind(string kind) => kind switch
    {
        "Recording" => T("Recording"), "Light capture" => T("Light capture"), "Lighting snapshot" => T("Lighting snapshot"), "Session" => T("Capture session"), _ => T("Report"),
    };

    async Task SendLogsDialog()
    {
        if (_game is not { } g) return;
        var (docs, bin) = (Docs, g.Bin);
        var (items, captures) = await Task.Run(() => (SendLogs.Collect(bin, docs, App.LogPath), GameCaptures.List(docs)));
        var crash = SendLogs.RecentCrash(items, DateTime.Now);
        var session = RelaySessionStore.Load();
        var offered = captures.Take(3).ToList();
        // (the newest captures of the last 3 days, up to 3 and 16 MB, start ticked)
        var ticked = new HashSet<GameCapture>();
        foreach (var c in offered.Where(c => DateTime.Now - c.When < TimeSpan.FromDays(3)).Take(3))
            if (ticked.Sum(t => t.Size) + c.Size <= 16L * 1024 * 1024) ticked.Add(c);
        var culprit = await Task.Run(() => SendLogs.Culprit(items, DateTime.Now));
        var target = culprit switch { "apex" => 1, "modernization" => 2, _ => 0 }; // 0 not sure, 1 Apex Radiance, 2 Sims 3 Modernization
        var provider = "discord";

        var body = new StackPanel { Spacing = Design.Space.X4, Width = Design.Dialogs.Medium };
        var form = new StackPanel { Spacing = Design.Space.X4 };
        body.Children.Add(form);

        var what = new TextBox { AcceptsReturn = true, TextWrapping = TextWrapping.Wrap, Height = Design.Space.X16, PlaceholderText = T("For example: the kitchen goes dark when I turn on the ceiling lamp") };
        AutomationProperties.SetName(what, T("What happened?"));
        var whatHead = new TextBlock { FontSize = Design.TextSize.Body };
        whatHead.Inlines.Add(new Run { Text = T("What happened?") });
        whatHead.Inlines.Add(new Run { Text = "  " + T("Optional"), Foreground = Res("ApexMutedBrush"), FontSize = Design.TextSize.Small });
        form.Children.Add(new StackPanel { Spacing = Design.Space.X2, Children = { whatHead, what } });

        var seg = new Design.Segmented([(null, T("Not sure")), (null, "Apex Radiance"), (null, "Sims 3 Modernization")], target, n => target = n);
        var sendTo = new StackPanel { Spacing = Design.Space.X2, Children = { new TextBlock { Text = T("Send to"), FontSize = Design.TextSize.Body }, seg } };
        if (culprit is not null) sendTo.Children.Add(Hint("scan-search", T("The crash happened inside {0}", ReportTarget(culprit))));
        else sendTo.Children.Add(Hint("info", T("Apex Radiance gets it and passes it on when it belongs to another mod")));
        form.Children.Add(sendTo);

        // what goes: the crash, each capture with its picture and a tick, the logs folded into one row
        var rows = new StackPanel();
        if (crash is not null)
        {
            var at = crash.Written;
            var crashRow = Row(null, T("The game closed on its own"), Day(at, hour: true) + " · " + T("Its crash file goes along"), null);
            ((Grid)crashRow.Child).Children.Insert(0, Slot(IconTile("triangle-alert", ((SolidColorBrush)Res("ApexWarningBrush")).Color)));
            rows.Children.Add(crashRow);
        }
        var size = new TextBlock { FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        List<SendLogs.Item> kept = [], dropped = [];
        var logsDetail = new StackPanel { Spacing = Design.Space.X1 / 2, Visibility = Visibility.Collapsed, Margin = new Thickness(0, Design.Space.X2, 0, 0) };
        var logsRow = Row(null, "", "", null, logsDetail);
        ((Grid)logsRow.Child).Children.Insert(0, Slot(RowIcon("file-text")));
        var logsWords = ((Grid)logsRow.Child).Children.OfType<StackPanel>().First();
        var chevron = Lucide.Icon("chevron-down", Design.Size.IconSmall, Res("ApexMutedBrush"));
        Grid.SetColumn(chevron, 2);
        chevron.VerticalAlignment = VerticalAlignment.Center;
        ((Grid)logsRow.Child).Children.Add(chevron);
        logsRow.Tapped += (_, _) =>
        {
            logsDetail.Visibility = logsDetail.Visibility == Visibility.Visible ? Visibility.Collapsed : Visibility.Visible;
            chevron.RenderTransformOrigin = new Windows.Foundation.Point(0.5, 0.5);
            chevron.RenderTransform = new RotateTransform { Angle = logsDetail.Visibility == Visibility.Visible ? 180 : 0 };
        };
        HandCursor.On(logsRow);
        Action<bool>? canSend = null;
        void Fit()
        {
            var picked = ticked.Sum(c => c.Size);
            (kept, dropped) = SendLogs.Fit(items, Math.Max(0, SendLogs.CapBytes - picked));
            ((TextBlock)logsWords.Children[0]).Text = kept.Count == 1 ? T("1 log") : T("{0} logs", kept.Count);
            var from = kept.Select(i => i.Name.Split('/')[0]).Distinct().Select(k => k switch
            {
                "game" => "The Sims 3", "modernization" => "Sims 3 Modernization", "s3ss" => "Sims3SettingsSetter", "launcher" => "Apex Launcher", "bridge" => T("RTX Remix bridge"), _ => "Apex Radiance",
            }).Distinct().ToList();
            if (logsWords.Children.Count > 2 && logsWords.Children[1] is TextBlock d) d.Text = from.Count > 0 ? string.Join(", ", from) : T("No logs found");
            else { var m = Muted(from.Count > 0 ? string.Join(", ", from) : T("No logs found")); (m.TextWrapping, m.TextTrimming) = (TextWrapping.NoWrap, TextTrimming.CharacterEllipsis); logsWords.Children.Insert(1, m); }
            logsDetail.Children.Clear();
            foreach (var i in kept) logsDetail.Children.Add(new TextBlock { Text = $"{i.Name}  ·  {ModRow.SizeText(Math.Min(i.Size, SendLogs.TextTail))}", FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
            if (dropped.Count > 0) logsDetail.Children.Add(new TextBlock { Text = T("{0} older files are left out to stay under 24 MB.", dropped.Count), FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap });
            var total = picked + kept.Sum(i => Math.Min(i.Size, SendLogs.TextTail));
            var over = picked > SendLogs.CapBytes;
            size.Text = over ? T("The captures you ticked pass 24 MB. Untick one to send.") : T("{0} in all. No saves or mods; your user name and PC name are hidden", ModRow.SizeText(total));
            size.Foreground = Res(over ? "ApexWarningBrush" : "ApexMutedBrush");
            canSend?.Invoke(!over);
        }
        foreach (var c in offered)
        {
            var tick = new CheckBox { IsChecked = ticked.Contains(c), MinWidth = 0, Padding = new Thickness(0) };
            var title = c.Title.Length > 0 ? c.Title : CaptureKind(c.Kind);
            AutomationProperties.SetName(tick, title);
            var row = Row(null, title, $"{CaptureKind(c.Kind)} · {Day(c.When, hour: true)} · {ModRow.SizeText(c.Size)}", tick);
            var grid = (Grid)row.Child;
            FrameworkElement pic = Slot(RowIcon(CaptureIcon(c.Kind)));
            if (c.Shot is { } shot)
                pic = new Border { Width = Design.Space.X16, Height = Design.Size.Tile, CornerRadius = new CornerRadius(Design.Radius.Tag), Background = Res("ApexTileBrush"),
                    Child = new Image { Stretch = Stretch.UniformToFill, Source = new BitmapImage(new Uri(shot)) { DecodePixelWidth = 128 } } };
            pic.VerticalAlignment = VerticalAlignment.Center;
            grid.Children.Insert(0, pic);
            foreach (var t in grid.Children.OfType<StackPanel>().SelectMany(p => p.Children.OfType<TextBlock>())) { t.TextWrapping = TextWrapping.NoWrap; t.TextTrimming = TextTrimming.CharacterEllipsis; }
            tick.Checked += (_, _) => { ticked.Add(c); Fit(); };
            tick.Unchecked += (_, _) => { ticked.Remove(c); Fit(); };
            row.Tapped += (_, e) => { if (e.OriginalSource is DependencyObject o && Inside(o, tick)) return; tick.IsChecked = tick.IsChecked != true; };
            HandCursor.On(row);
            rows.Children.Add(row);
        }
        rows.Children.Add(logsRow);
        form.Children.Add(rows);
        if (captures.Count > offered.Count)
            form.Children.Add(Muted(captures.Count - offered.Count == 1 ? T("1 older capture stays on this PC") : T("{0} older captures stay on this PC", captures.Count - offered.Count)));
        else if (captures.Count == 0)
            form.Children.Add(Muted(T("Captures you save in the game's Report a problem page show here")));

        // the size and who sends it, under the list
        var foot = new StackPanel { Spacing = Design.Space.X2 };
        var sizeLine = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2 };
        sizeLine.Children.Add(Lucide.Icon("lock", Design.Size.IconSmall, Res("ApexMutedBrush")));
        sizeLine.Children.Add(size);
        foot.Children.Add(sizeLine);
        var account = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2 };
        void Account()
        {
            account.Children.Clear();
            account.Children.Add(Lucide.Icon("user", Design.Size.IconSmall, Res("ApexMutedBrush")));
            if (session is { } s)
            {
                account.Children.Add(new TextBlock { Text = T("Sent as {0} ({1})", s.User.Name, s.User.Provider == "github" ? "GitHub" : "Discord"), FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center });
                account.Children.Add(SmallLink(T("Sign out"), async () => { await Relay.SignOut(s.Token); RelaySessionStore.Clear(); session = null; Account(); }));
            }
            else
            {
                var other = provider == "discord" ? "GitHub" : "Discord";
                account.Children.Add(new TextBlock { Text = T("The first time, you sign in with {0} in your browser", provider == "github" ? "GitHub" : "Discord"), FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center });
                account.Children.Add(SmallLink(T("Use {0}", other), () => { provider = provider == "discord" ? "github" : "discord"; Account(); return Task.CompletedTask; }));
            }
        }
        Account();
        foot.Children.Add(account);
        form.Children.Add(foot);

        // while it sends: one line and a bar under the list, the list dimmed; the human check shows here too
        var status = new StackPanel { Spacing = Design.Space.X3, Visibility = Visibility.Collapsed };
        var statusText = new TextBlock { FontSize = Design.TextSize.Body, TextWrapping = TextWrapping.Wrap };
        var bar = new ProgressBar { IsIndeterminate = true };
        var check = new Border();
        status.Children.Add(statusText);
        status.Children.Add(bar);
        status.Children.Add(check);
        body.Children.Add(status);

        var d = new ContentDialog
        {
            Tag = "bug", Title = T("Report a problem"), Content = DialogScroll(body, 620), PrimaryButtonText = T("Send report"), CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
        };
        d.Opened += (_, _) => what.Focus(FocusState.Programmatic);
        canSend = ok => d.IsPrimaryButtonEnabled = ok;
        Fit();
        CancellationTokenSource? cts = null;
        var stage = 0; // 0 form, 1 sending, 2 sent, 3 failed
        string? zip = null, info = null, issue = null;
        var repo = Releases.Apex;
        d.CloseButtonClick += (_, _) => cts?.Cancel();
        d.PrimaryButtonClick += async (_, a) =>
        {
            if (stage == 2) { return; }                                     // (See your reports: the dialog closes, below)
            if (stage == 3) { if (zip is not null && info is not null) SendLogsFallback.Run(repo, zip, info, OpenShell); return; }
            a.Cancel = true;
            var hold = a.GetDeferral();
            stage = 1;
            (form.Opacity, form.IsHitTestVisible, status.Visibility) = (0.45, false, Visibility.Visible);
            (d.IsPrimaryButtonEnabled, d.PrimaryButtonText) = (false, T("Sending…"));
            statusText.Text = T("Packing the logs and captures");
            cts = new CancellationTokenSource();
            var targetKey = target switch { 1 => "apex", 2 => "modernization", _ => culprit ?? "apex" };
            repo = targetKey == "modernization" ? Releases.Modernization : Releases.Apex;
            var title = TitleOf(what.Text, ticked);
            try
            {
                var gpu = await Task.Run(() => Gpu.Vulkan().Card);
                info = $"Apex Radiance: {_state?.ApexVersion ?? "not installed"}\nApex Launcher: {App.Version}\nSims 3 Modernization: {(Known(Components.Modernization) is { Length: > 0 } m ? m : "not installed")}\nWindows: {Environment.OSVersion.Version}\nGPU: {gpu ?? "unknown"}";
                var report = info + (target == 0 ? "\nThe player was not sure which mod this is about." : "") + (what.Text.Trim().Length > 0 ? "\n\n## What happened\n\n" + what.Text.Trim() : "")
                    + (ticked.Count > 0 ? "\n\n## Captures\n\n" + string.Join("\n", ticked.OrderByDescending(c => c.When).Select(c => $"- {(c.Title.Length > 0 ? c.Title : c.Kind)} ({c.Kind})")) : "");
                var picked = ticked.OrderByDescending(c => c.When).ToList();
                zip = await Task.Run(() => SendLogs.Zip(Path.Combine(docs, "ApexReports"), kept, dropped, info, picked));
                var (r, why) = await Deliver(session, provider, targetKey, SendLogs.Scrub(title), SendLogs.Scrub(report) + "\n", zip, statusText, check, s => session = s, cts.Token);
                if (r is { } done)
                {
                    stage = 2;
                    issue = done.IssueUrl;
                    if (!done.Duplicate)
                    {
                        SentReports.Add(new SentReport { Id = done.ReportId, Title = title, Target = targetKey, Sent = DateTime.UtcNow, IssueUrl = done.IssueUrl });
                        _reports = null;
                    }
                    Sent(done, picked.Count, kept.Count);
                }
                else Failed(why ?? T("Something went wrong. The report was saved on this PC."));
            }
            catch (Exception e)
            {
                App.Log(e);
                Failed(T("Something went wrong. The report was saved on this PC."));
            }
            finally { hold.Complete(); }
        };

        void Sent(ReportDone done, int caps, int logs)
        {
            d.Title = done.Duplicate ? T("Already reported") : T("Report sent");
            body.Children.Clear();
            body.Children.Add(Design.Dialogs.Words(done.Duplicate ? T("This report was already sent. Report {0} is the existing one.", done.ReportId)
                : T("Thank you. Health shows when a developer looks at it or answers.")));
            var summary = Row(null, TitleOf(what.Text, ticked), $"{done.ReportId} · " + (caps == 1 ? T("1 capture") : T("{0} captures", caps)) + ", " + (logs == 1 ? T("1 log") : T("{0} logs", logs)),
                Uri.TryCreate(done.IssueUrl, UriKind.Absolute, out var u) && u.Scheme == "https" ? SmallLink(T("Open on GitHub"), () => { OpenShell(u.AbsoluteUri, null); return Task.CompletedTask; }) : null);
            ((Grid)summary.Child).Children.Insert(0, IconTile("check", ((SolidColorBrush)Res("ApexSuccessBrush")).Color));
            body.Children.Add(new StackPanel { Children = { summary } });
            (d.PrimaryButtonText, d.IsPrimaryButtonEnabled, d.CloseButtonText) = (T("See your reports"), true, T("Close"));
        }

        void Failed(string why)
        {
            stage = 3;
            d.Title = T("Could not send");
            body.Children.Clear();
            body.Children.Add(Design.Dialogs.Words(why));
            if (zip is not null)
                body.Children.Add(Muted(T("Your report was saved as {0}. You can send it on GitHub instead: your browser opens a new issue, drag the zip into it.", zip)));
            (d.PrimaryButtonText, d.IsPrimaryButtonEnabled, d.CloseButtonText) = (zip is null ? "" : T("Open GitHub issue"), zip is not null, T("Close"));
        }

        var result = await ShowDialog(d);
        cts?.Cancel();
        if (stage == 2)
        {
            ReportsChanged();
            if (result == ContentDialogResult.Primary) OpenReports();
        }
    }

    static StackPanel Hint(string icon, string text)
    {
        var s = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2 };
        s.Children.Add(Lucide.Icon(icon, Design.Size.IconSmall, Res("ApexMutedBrush")));
        s.Children.Add(new TextBlock { Text = text, FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center });
        return s;
    }

    // the dialog's rows start their words at one line: an icon sits in the width of a capture's picture
    static Border Slot(FrameworkElement icon)
    {
        icon.HorizontalAlignment = HorizontalAlignment.Left;
        return new Border { Width = Design.Space.X16, Child = icon, VerticalAlignment = VerticalAlignment.Center };
    }

    static bool Inside(DependencyObject o, DependencyObject parent)
    {
        for (var p = o; p is not null; p = VisualTreeHelper.GetParent(p)) if (p == parent) return true;
        return false;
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

    // signs in if needed (in the browser, waiting here), then sends; the human check opens inside the same dialog
    async Task<(ReportDone? Done, string? Why)> Deliver(RelaySession? session, string provider, string target, string title, string body, string zip,
        TextBlock status, Border check, Action<RelaySession> signedIn, CancellationToken ct)
    {
        var relay = Relay;
        string Msg<TR>(RelayResult<TR> r) => T(RelayText.For(r.Error), r.RetryAfterS);
        if (session is null)
        {
            status.Text = T("Finish signing in in your browser. This continues by itself.");
            var start = await relay.Start(provider, ct);
            if (!start.Ok) return (null, Msg(start));
            OpenShell(start.Value!.LoginUrl, null);
            using var wait = CancellationTokenSource.CreateLinkedTokenSource(ct);
            wait.CancelAfter(TimeSpan.FromMinutes(5));
            var r = await relay.WaitLogin(start.Value, wait.Token);
            if (!r.Ok) return (null, Msg(r));
            session = r.Value!;
            RelaySessionStore.Save(session);
            signedIn(session);
        }
        status.Text = T("Sending {0}", ModRow.SizeText(new FileInfo(zip).Length));
        var sent = await Captcha.Send(relay, new InlineCaptcha(check, status, relay.BaseUrl), session.Token, target, title, body, zip, ct);
        if (sent.Error == RelayError.LoginExpired) RelaySessionStore.Clear();
        return sent.Ok ? (sent.Value!, null) : (null, Msg(sent));
    }
}

// The human check inside the report's own dialog, with WebView2 (the Windows 11 runtime); no runtime = Unavailable, and the dialog
// offers the GitHub issue instead.
sealed class InlineCaptcha(Border host, TextBlock status, string relayBase) : ICaptcha
{
    public async Task<CaptchaOutcome> Solve(string pageUrl, bool retry, CancellationToken ct)
    {
        var wv = new WebView2 { Height = 300, HorizontalAlignment = HorizontalAlignment.Stretch };
        host.Child = wv;
        var before = status.Text;
        status.Text = T(retry ? RelayText.For(RelayError.CaptchaFailed) : "One quick check before sending");
        try { await wv.EnsureCoreWebView2Async(); }
        catch (Exception e) { App.Log(e); host.Child = null; return new(null, true); } // (runtime missing or broken)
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
        host.Child = null;
        status.Text = before;
        try { wv.Close(); } catch (Exception) { }
        return new(token);
    }
}
