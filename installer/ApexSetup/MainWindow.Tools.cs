using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using static ApexSetup.Strings;
using static ApexSetup.ModernizationTools;

namespace ApexSetup;

// Health's tools: one section per source (Apex Radiance's own, Sims 3 Modernization's), one row per tool of its manifest. The
// launcher knows no tool by name: a row shows the manifest's title and description, an option choice and Run, then the progress
// and the result (ModernizationTools). A "bench-v1" result gets the FPS and hitch table; any result gets its measurements.
public sealed partial class MainWindow
{
    Tool? _toolRunning;                       // the tool running from here (the one a Cancel stops)
    CancellationTokenSource? _toolCts;
    int _toolPct;
    string _toolText = "";
    string? _toolNote;                        // what the last stop or a stale lock says
    readonly Dictionary<string, Run> _toolDone = new();      // the last run of each tool, until the launcher closes
    readonly Dictionary<string, int> _toolOption = new();    // the option chosen per tool
    StackPanel? _toolsHost;

    bool ToolBusy => _toolRunning is not null;

    // the sections, below Health's checks (nothing when no source has a tool)
    void ToolSections(StackPanel body)
    {
        _toolsHost = new StackPanel { Spacing = 24 };
        FillTools();
        body.Children.Add(_toolsHost);
    }

    void FillTools()
    {
        if (_toolsHost is not { } host) return;
        host.Children.Clear();
        var bin = _game?.Bin;
        var lockNow = bin is null ? (LockState.None, "") : ReadLock(bin);
        var running = Games.IsRunning();
        foreach (var src in Sources(bin))
        {
            var sec = new StackPanel { Spacing = 4 };
            sec.Children.Add(SectionTitle(T(src.Title)));
            var rows = new StackPanel { Spacing = 4 };
            foreach (var tool in src.Tools) rows.Children.Add(ToolRow(tool, lockNow.Item1, running));
            sec.Children.Add(rows);
            if (_toolNote is { } note) sec.Children.Add(new TextBlock { Text = T(note), FontSize = 12, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap });
            else if (lockNow.Item1 == LockState.Stale) sec.Children.Add(new TextBlock { Text = T("A previous run did not finish. The next run tidies up."), FontSize = 12, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap });
            if (_settings.LastToolRunAt is { } at && _settings.LastToolRunText is { Length: > 0 } last)
                sec.Children.Add(new TextBlock { Text = T("Last run: {0}, {1}", at.ToLocalTime().ToString("g", LangCulture()), last), FontSize = 12, Foreground = Res("ApexMutedBrush") });
            host.Children.Add(sec);
        }
    }

    FrameworkElement ToolRow(Tool tool, LockState lockState, bool gameRunning)
    {
        var mine = _toolRunning == tool;
        var why = mine ? null : WhyNot(tool, ToolBusy && _toolRunning!.DrivesGame, gameRunning, lockState);
        var detail = tool.Description + (tool.Minutes > 0 ? (tool.Description.Length > 0 ? " · " : "") + T("About {0} min", tool.Minutes) : "");
        FrameworkElement? action;
        if (mine)
        {
            var cancel = Button(T("Cancel"), () => _toolCts?.Cancel());
            AutomationProperties.SetAutomationId(cancel, "Tool" + tool.Id + "Cancel");
            action = cancel;
        }
        else
        {
            var act = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
            if (tool.Options.Count > 1)
            {
                var pick = new ComboBox { Width = 210, VerticalAlignment = VerticalAlignment.Center };
                foreach (var o in tool.Options) pick.Items.Add(o.Label);
                pick.SelectedIndex = Math.Min(_toolOption.GetValueOrDefault(tool.Id), tool.Options.Count - 1);
                pick.SelectionChanged += (_, _) => _toolOption[tool.Id] = Math.Max(0, pick.SelectedIndex);
                AutomationProperties.SetName(pick, tool.Title);
                act.Children.Add(pick);
            }
            var run = Button(T("Run"), () => RunTool(tool), accent: true);
            run.IsEnabled = why is null && !_busy && !_running;
            if (why is not null) ToolTipService.SetToolTip(run, T(why));
            AutomationProperties.SetAutomationId(run, "Tool" + tool.Id + "Run");
            act.Children.Add(run);
            action = act;
        }
        var stack = new StackPanel();
        stack.Children.Add(Line(RowIcon(tool.ResultKind == BenchKind ? "gauge" : "activity"), tool.Title, detail, action));
        if (mine)
        {
            var prog = new StackPanel { Spacing = 6, Margin = new Thickness(20, 0, 20, 16) };
            prog.Children.Add(new ProgressBar { Maximum = 100, Value = _toolPct });
            prog.Children.Add(new TextBlock { Text = _toolText, FontSize = 12, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap });
            stack.Children.Add(prog);
        }
        else if (why is not null && !mine && why != "") stack.Children.Add(new TextBlock { Text = T(why), FontSize = 12, Foreground = Res("ApexMutedBrush"), Margin = new Thickness(76, -6, 20, 12) });
        if (!mine && _toolDone.TryGetValue(tool.Id, out var done)) stack.Children.Add(ToolResult(tool, done));
        return Glass(stack);
    }

    async void RunTool(Tool tool) => await RunToolAsync(tool);

    // also the report's "Run benchmark first": the same run, then the caller goes on
    async Task RunToolAsync(Tool tool)
    {
        if (ToolBusy || _game is not { } g) return;
        if (WhyNot(tool, false, Games.IsRunning(), ReadLock(g.Bin).State) is { } why) { await Message(T(why), ""); return; }
        var option = tool.Options.Count == 0 ? null : tool.Options[Math.Min(_toolOption.GetValueOrDefault(tool.Id), tool.Options.Count - 1)];
        var dir = Path.Combine(Paths.Data, "tools");
        Directory.CreateDirectory(dir);
        var path = Path.Combine(dir, tool.Id + "-" + DateTime.Now.ToString("yyyyMMdd-HHmmss") + ".json");
        _toolRunning = tool; _toolCts = new CancellationTokenSource(); _toolPct = 0; _toolText = ""; _toolNote = null;
        _toolDone.Remove(tool.Id);
        FillTools();
        var cts = _toolCts;
        Run run;
        try
        {
            run = await RunAsync(tool, option, path, (pct, text) => DispatcherQueue.TryEnqueue(() =>
            {
                (_toolPct, _toolText) = (pct, text);
                if (_toolRunning == tool) FillTools();
            }), cts.Token);
        }
        finally { _toolRunning = null; _toolCts = null; cts.Dispose(); }
        _toolDone[tool.Id] = run;
        if (run.Outcome == Outcome.Cancelled) _toolNote = "Stopped. The next run tidies up.";
        else if (run.Outcome == Outcome.Pass && run.Result is { } res)
        {
            _settings.LastToolRunAt = DateTime.UtcNow;
            var arm = res.Arms.FirstOrDefault(a => a.Name == "on") ?? res.Arms.FirstOrDefault();
            if (tool.ResultKind == BenchKind) _settings.LastBenchPath = run.ResultPath;
            _settings.LastToolRunText = tool.Title + (arm is null ? "" : ": " + T("{0} FPS average", Num(arm.FpsAvg)));
            _settings.Save();
        }
        FillTools();
    }

    string Num(double v) => v.ToString(v >= 100 ? "0" : "0.#", LangCulture());

    // what a finished run shows: its table (bench-v1), its measurements, or only its words
    FrameworkElement ToolResult(Tool tool, Run run)
    {
        var box = new StackPanel { Spacing = 10, Margin = new Thickness(20, 0, 20, 20) };
        var res = run.Result;
        if (run.Outcome == Outcome.Cancelled) { box.Children.Add(SoftText(T("Cancelled"))); return box; }
        if (run.Outcome == Outcome.Fail || res is null)
        {
            box.Children.Add(new TextBlock { Text = T("Failed") + (run.Reason.Length > 0 ? ": " + run.Reason : ""), FontSize = 13, TextWrapping = TextWrapping.Wrap, Foreground = Res("ApexErrorBrush") });
            var logDir = res?.Log is { Length: > 0 } l ? Path.GetDirectoryName(l) : Path.GetDirectoryName(run.ResultPath);
            if (!string.IsNullOrEmpty(logDir)) box.Children.Add(Button(T("Open log folder"), () => OpenFolder(logDir)));
            return box;
        }
        box.Children.Add(SoftText(T("Passed")));
        if (tool.ResultKind == BenchKind && res.Arms.Count > 0)
        {
            var pair = Pair(res);
            var arms = pair is { } p ? new[] { p.On, p.Off } : res.Arms.Take(1).ToArray();
            var head = new List<string> { "" };
            head.AddRange(arms.Select(a => a.Name == "on" ? T("On") : a.Name == "off" ? T("Off") : a.Name));
            if (pair is not null) head.Add(T("Difference"));
            var data = new List<string[]>();
            void Row(string label, Func<Arm, double> f, string unit = "")
            {
                var cells = new List<string> { label };
                cells.AddRange(arms.Select(a => Num(f(a)) + unit));
                if (pair is { } q) { var d = f(q.On) - f(q.Off); cells.Add((d > 0 ? "+" : "") + Num(d) + unit); }
                data.Add(cells.ToArray());
            }
            Row(T("FPS average"), a => a.FpsAvg);
            Row(T("1% low"), a => a.FpsP1);
            Row(T("Hitch p99"), a => a.HitchP99Ms, " ms");
            Row(T("Hitch max"), a => a.HitchMaxMs, " ms");
            Row(T("Long freezes"), a => a.Over1000);
            box.Children.Add(Table(head.ToArray(), data));
        }
        if (res.Metrics.Count > 0)
            box.Children.Add(Table([T("Measurements"), T("Value")], res.Metrics.Select(m => new[] { (m.Source.Length > 0 ? m.Source + ": " : "") + m.Name, Num(m.Value) + (m.Unit.Length > 0 ? " " + m.Unit : "") }).ToList()));
        return box;
    }

    static TextBlock SoftText(string text) => new() { Text = text, FontSize = 13, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap };

    // a plain table: the first column left and wide, the rest right-aligned
    static Grid Table(string[] head, List<string[]> rows)
    {
        var g = new Grid { ColumnSpacing = 16, RowSpacing = 4 };
        for (var c = 0; c < head.Length; c++) g.ColumnDefinitions.Add(new ColumnDefinition { Width = c == 0 ? new GridLength(1, GridUnitType.Star) : GridLength.Auto, MinWidth = c == 0 ? 0 : 72 });
        void Cell(string text, int r, int c, bool bold)
        {
            var t = new TextBlock { Text = text, FontSize = 13, FontWeight = bold ? FontWeights.SemiBold : FontWeights.Normal, TextAlignment = c == 0 ? TextAlignment.Left : TextAlignment.Right, TextTrimming = TextTrimming.CharacterEllipsis };
            if (bold) t.Foreground = Res("ApexMutedBrush");
            Grid.SetRow(t, r); Grid.SetColumn(t, c);
            g.Children.Add(t);
        }
        for (var r = 0; r <= rows.Count; r++) g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        for (var c = 0; c < head.Length; c++) Cell(head[c], 0, c, true);
        for (var r = 0; r < rows.Count; r++) for (var c = 0; c < head.Length && c < rows[r].Length; c++) Cell(rows[r][c], r + 1, c, false);
        return g;
    }
}
