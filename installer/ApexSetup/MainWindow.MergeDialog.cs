using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.System;
using static ApexSetup.Strings;

namespace ApexSetup;

// The merge dialog: every mod that goes in, in the order that counts, what conflicts and the player's choice for it, planned
// again at each change, so what it says is what runs. And the bar over the list when a merge still uses an older version of a mod.
public sealed partial class MainWindow
{
    // ---------- the merge ----------

    const int ScriptsOut = 0, ScriptsApart = 1, ScriptsIn = 2;

    async Task MergeAsync(List<ModRow> rows, string? name, string? folder)
    {
        if (_game is null) return;
        if (rows.Count == 0) { SetInfo(ModsInfo, InfoBarSeverity.Informational, T("These mods can't be merged"), T("Select at least two packages that can be merged.")); return; }
        var mods = rows.Select(r => r.File).ToList();
        folder ??= rows.Select(r => DirOf(r.File)).GroupBy(d => d).OrderByDescending(g => g.Count()).First().Key;
        name ??= ModMerge.FreeName(Docs, folder, (Path.GetFileName(folder) is { Length: > 0 } f ? f : "Mods") + "-merged");
        if (await MergeDialog(Docs, mods, name, folder) is not { } jobs) return;
        var (done, error) = await MergeRunDialog(jobs);
        // (the game's caches point at the files as they were: cleared, a mod that looks missing in the game shows again)
        if (done.Count > 0)
        {
            var left = mods.Count - done.Sum(r => r.Mods);
            SetInfo(ModsInfo, error is null ? InfoBarSeverity.Success : InfoBarSeverity.Warning, T("{0} mods merged into {1}", done.Sum(r => r.Mods), string.Join(", ", done.Select(r => r.Merged.Name))),
                (error is null ? "" : T("The rest was not merged.") + " ") + (left == 0 ? "" : left == 1 ? T("1 mod was left out.") + " " : T("{0} mods were left out.", left) + " ")
                + T("Something missing in the game? Clear its caches."), T("Clear game caches"), async () => await ClearCachesAfterMerge());
        }
        await ModsAgain();
    }

    // the merges to run, as the dialog showed them, or null
    async Task<List<MergeJob>?> MergeDialog(string docs, List<ModFile> mods, string name, string folder)
    {
        var choices = new MergeChoices();
        List<MergePlan> plans = [];
        MergePlan? scripts = null;
        string? trouble = null;
        int want = 1, got = 0; // (a change raises want; got follows once the plan made for it is on screen)
        bool planning = false, closed = false, parts = false;
        var scriptMods = 0;
        var views = new List<MergeRowView>();
        var timer = DispatcherQueue.CreateTimer();
        timer.IsRepeating = false;

        var d = new ContentDialog
        {
            Tag = "merge", Title = T("Merge {0} mods", mods.Count), PrimaryButtonText = T("Merge"), IsPrimaryButtonEnabled = false, CloseButtonText = T("Cancel"),
            DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
            // (its own accent: the template's default look is lost when the steps change the buttons)
            PrimaryButtonStyle = (Style)Application.Current.Resources["AccentButtonStyle"],
        };
        var box = new TextBox { Header = T("Name of the merged package"), Text = name };
        var line = Muted(T("Checking {0} mods…", mods.Count));
        AutomationProperties.SetLiveSetting(line, AutomationLiveSetting.Polite);
        // (the line the check runs along keeps its room when it is done: nothing under it moves)
        var busy = new ProgressBar { IsIndeterminate = true, MinHeight = 3 };
        AutomationProperties.SetName(busy, T("Checking the mods…"));
        var status = new StackPanel { Spacing = 10 };
        status.Children.Add(busy);
        status.Children.Add(line);
        var notices = new StackPanel { Spacing = 8, Visibility = Visibility.Collapsed };
        var list = new ListView
        {
            ItemsSource = choices.Rows, SelectionMode = ListViewSelectionMode.Single, CanDragItems = true, CanReorderItems = true, AllowDrop = true, MaxHeight = 320,
            ItemTemplate = (DataTemplate)Microsoft.UI.Xaml.Markup.XamlReader.Load("<DataTemplate xmlns=\"http://schemas.microsoft.com/winfx/2006/xaml/presentation\"><Grid/></DataTemplate>"),
            ItemContainerStyle = new Style(typeof(ListViewItem))
            {
                BasedOn = (Style)Application.Current.Resources["DefaultListViewItemStyle"],
                Setters =
                {
                    new Setter(Control.PaddingProperty, new Thickness(12, 4, 8, 4)), new Setter(Control.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch),
                    new Setter(FrameworkElement.MinHeightProperty, 52.0),
                },
            },
        };
        AutomationProperties.SetName(list, T("Order"));
        // the whole order, folded: the choices of the first step set it; it is there to drag for whoever wants to
        var orderList = new StackPanel { Spacing = Design.Space.X2, Visibility = Visibility.Collapsed };
        orderList.Children.Add(Muted(T("If two mods change the same thing, the game uses the one higher up. Drag to change the order, or use the arrows.")));
        orderList.Children.Add(new Border { Child = list, CornerRadius = new CornerRadius(Design.Radius.Control), BorderThickness = new Thickness(1), BorderBrush = Res("ApexHairlineBrush"), Background = Res("ApexRaisedBrush") });
        var orderLine = new Grid();
        var orderText = new TextBlock { FontSize = 14, FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center };
        var orderMark = Lucide.Icon("chevron-down", 16, Res("ApexSoftTextBrush"));
        orderMark.HorizontalAlignment = HorizontalAlignment.Right;
        orderLine.Children.Add(orderText);
        orderLine.Children.Add(orderMark);
        var orderToggle = new Button { Content = orderLine, HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch, MinHeight = 44,
            Padding = new Thickness(Design.Space.RowPad, 0, Design.Space.RowPad, 0), CornerRadius = new CornerRadius(Design.Radius.Control), BorderThickness = new Thickness(1),
            BorderBrush = Res("ApexCardBorderBrush"), Background = Res("ApexClearBrush") };
        orderToggle.Click += (_, _) =>
        {
            orderList.Visibility = orderList.Visibility == Visibility.Visible ? Visibility.Collapsed : Visibility.Visible;
            orderMark.RenderTransformOrigin = new Windows.Foundation.Point(0.5, 0.5);
            orderMark.RenderTransform = new RotateTransform { Angle = orderList.Visibility == Visibility.Visible ? 180 : 0 };
        };
        var order = new StackPanel { Spacing = Design.Space.X2, Visibility = Visibility.Collapsed, Children = { orderToggle, orderList } };
        var leftOut = new StackPanel { Spacing = 8, Visibility = Visibility.Collapsed };
        // the script mods: a choice said near the top, as the last one made (a separate package at first: every mod is merged,
        // and the creators' wish to keep scripts apart is kept)
        var scriptWay = _settings.MergeScripts is ScriptsOut or ScriptsApart or ScriptsIn ? _settings.MergeScripts.Value : ScriptsApart;
        var scriptHost = new StackPanel { Spacing = 8, Visibility = Visibility.Collapsed };
        var partsRow = Toggle(null, T("Divide into parts of about 1 GB"), T("For very large merges"), false, on => { parts = on; Changed(0); });
        partsRow.Visibility = Visibility.Collapsed;

        // two steps: the choices (the conflicts, the script mods), only when there are any; then the merge itself to confirm
        var step = 2;
        var hadChoices = false; string? clashKey = null;
        var steps = new TextBlock { FontSize = Design.TextSize.Caption, Visibility = Visibility.Collapsed };
        var clashHost = new StackPanel { Spacing = Design.Space.HeadToBody };
        var choicesPanel = new StackPanel { Spacing = Design.Space.HeadToBody, Children = { clashHost, scriptHost } };
        var confirm = new StackPanel { Spacing = Design.Space.X4 };
        foreach (var e in new UIElement[] { box, status, notices, leftOut, order, partsRow, Muted(T("The originals are kept in {0}. Split puts them back as they were.", Path.GetRelativePath(Path.GetDirectoryName(Backups.Root) ?? Backups.Root, ModMerge.Folder(Docs)))) }) confirm.Children.Add(e);
        var body = new StackPanel { Spacing = Design.Space.X4, Width = Design.Dialogs.Large, Children = { steps, choicesPanel, confirm } };
        void Steps()
        {
            choicesPanel.Visibility = step == 1 ? Visibility.Visible : Visibility.Collapsed;
            confirm.Visibility = step == 2 ? Visibility.Visible : Visibility.Collapsed;
            steps.Visibility = hadChoices ? Visibility.Visible : Visibility.Collapsed;
            steps.Inlines.Clear();
            // (the step shown in the text's own colour, the other muted)
            Microsoft.UI.Xaml.Documents.Run Part(string text, bool now)
            {
                var r = new Microsoft.UI.Xaml.Documents.Run { Text = text, FontWeight = now ? FontWeights.SemiBold : FontWeights.Normal };
                if (!now) r.Foreground = Res("ApexMutedBrush");
                return r;
            }
            steps.Inlines.Add(Part("1  " + T("Choices"), step == 1));
            steps.Inlines.Add(new Microsoft.UI.Xaml.Documents.Run { Text = "   ›   " });
            steps.Inlines.Add(Part("2  " + T("Confirm"), step == 2));
            d.SecondaryButtonText = step == 2 && hadChoices ? T("Back") : "";
        }
        d.Content = new ScrollViewer { Content = body, MaxHeight = Math.Clamp(Content.XamlRoot.Size.Height - 220, 300, 640), Margin = new Thickness(0, 0, -14, 0), Padding = new Thickness(0, 0, 14, 0) };

        // ---- the plan, off the window's thread, a moment after the last change ----
        bool CanRun() => trouble is null && plans.Count > 0 && plans.All(p => p.CanRun) && scripts?.CanRun != false;
        bool Ready() => got == want && CanRun();
        string Named()
        {
            var n = box.Text.Trim();
            if (n.EndsWith(".package", StringComparison.OrdinalIgnoreCase)) n = n[..^8].TrimEnd();
            return n.Length > 0 ? n : name;
        }
        timer.Tick += (_, _) => Safe(Replan());
        void Changed(int wait)
        {
            want++;
            d.IsPrimaryButtonEnabled = false;
            (busy.IsIndeterminate, busy.Opacity) = (true, 1);
            AutomationProperties.SetAccessibilityView(busy, AccessibilityView.Content);
            Rows();
            timer.Stop();
            timer.Interval = TimeSpan.FromMilliseconds(Math.Max(1, wait));
            timer.Start();
        }
        void Decide(Func<MergeChoice, bool> which, bool put)
        {
            foreach (var r in choices.Rows.Where(which)) r.Pick = put;
            Changed(0);
        }
        async Task Replan()
        {
            if (planning) return;
            planning = true;
            try
            {
                while (got != want && !closed)
                {
                    var at = want;
                    var (n, how, split, o, left) = (Named(), scriptWay, parts, choices.Order, choices.LeaveOut);
                    try
                    {
                        var (made, apart) = await Task.Run(() =>
                        {
                            var p = ModMerge.PlanParts(docs, mods, n, folder, how == ScriptsIn, o, left, split ? ModMerge.PartBytes : long.MaxValue);
                            return (p, how == ScriptsApart && p[0].Scripts.ToList() is { Count: > 1 } s ? ModMerge.Plan(docs, s, n + " scripts", folder, true, o, left) : null);
                        });
                        if (closed) return;
                        if (at != want) continue; // (changed again meanwhile)
                        (plans, scripts, trouble) = (made, apart, null);
                        // (a mod that conflicts now and was not shown so: planned again without it, until the player decides)
                        if (!choices.Take(plans, scripts, o, left)) { want++; continue; }
                    }
                    catch (Exception e)
                    {
                        App.Log(e);
                        if (at != want) continue;
                        trouble = ErrorText(e);
                    }
                    got = at;
                }
            }
            finally { planning = false; }
            if (!closed) Fill();
        }

        // ---- what is on screen ----
        void Fill()
        {
            var inside = plans.Sum(p => p.Inputs.Count) + (scripts?.Inputs.Count ?? 0);
            var resources = plans.Sum(p => p.Resources) + (scripts?.Resources ?? 0);
            var bytes = plans.Sum(p => p.OutputBytes) + (scripts?.OutputBytes ?? 0);
            var made = plans.Count + (scripts is null ? 0 : 1);
            (busy.IsIndeterminate, busy.Opacity) = (false, 0);
            AutomationProperties.SetAccessibilityView(busy, AccessibilityView.Raw);
            d.Title = step == 1 || inside == mods.Count ? T("Merge {0} mods", mods.Count) : T("Merge {0} of the {1} mods selected", inside, mods.Count);
            line.Text = trouble is not null || inside < 2 ? "" : made == 1 ? // (one mod: no merge yet, and the reason is said below)
                T("Into {0} · {1} mods · {2} resources · {3}", PlaceTitle(folder).Title, inside, resources, ModRow.SizeText(bytes))
                : T("Into {0} · {1} packages · {2} mods · {3} resources · {4}", PlaceTitle(folder).Title, made, inside, resources, ModRow.SizeText(bytes));
            line.Visibility = line.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
            d.PrimaryButtonText = step == 1 ? T("Continue") : CanRun() ? T("Merge {0} mods", inside) : T("Check again");
            d.IsPrimaryButtonEnabled = true;
            Clashes();

            notices.Children.Clear();
            if (trouble is not null) notices.Children.Add(Warn(T("These mods can't be merged"), trouble));
            foreach (var r in plans.SelectMany(p => p.Refusals).DistinctBy(r => r.Text)) notices.Children.Add(Warn(T(r.Key, r.Args), null));
            foreach (var r in scripts?.Refusals ?? [])
                if (!plans.Any(p => p.Refusals.Any(x => x.Text == r.Text))) notices.Children.Add(Warn(T("The package of script mods can't be made"), T(r.Key, r.Args)));
            notices.Visibility = notices.Children.Count > 0 ? Visibility.Visible : Visibility.Collapsed;

            order.Visibility = choices.Rows.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
            orderText.Text = T("Order of the {0} mods", choices.Rows.Count);
            AutomationProperties.SetName(orderToggle, orderText.Text);
            Rows();

            leftOut.Children.Clear();
            var gone = choices.Others(plans, scripts);
            if (gone.Count > 0) leftOut.Children.Add(new TextBlock { Text = T("Left out"), FontSize = 14, FontWeight = FontWeights.SemiBold });
            // (each reason once, with the mods it holds for)
            foreach (var why in gone.Take(30).GroupBy(g => T(g.Reason.Key, g.Reason.Args)))
                leftOut.Children.Add(new StackPanel { Spacing = 2, Children = {
                    new TextBlock { Text = why.Key, FontSize = 13, Foreground = Res("ApexSoftTextBrush"), TextWrapping = TextWrapping.Wrap },
                    new TextBlock { Text = string.Join(", ", why.Select(g => Path.GetFileNameWithoutExtension(g.Mod.Name))), FontSize = 13, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap } } });
            if (gone.Count > 30) leftOut.Children.Add(Muted(T("and {0} more", gone.Count - 30)));
            leftOut.Visibility = gone.Count > 0 ? Visibility.Visible : Visibility.Collapsed;

            // (the first plan sets the script mods aside: how many there are does not change after it)
            if (scriptMods == 0 && plans.Count > 0 && plans[0].Scripts.Count() is > 0 and var n)
            {
                scriptMods = n;
                var ways = new List<(int How, (string Icon, string Title, string Text) Row)>();
                if (n > 1 && n < mods.Count) ways.Add((ScriptsApart, ("package", T("Merge the script mods in a separate package"), T("Creators of script mods usually ask not to merge them. In a separate package they are easy to put back."))));
                ways.Add((ScriptsIn, ("layers", n == 1 ? T("Include it in this merge") : T("Include them in this merge"), T("Everything in one package"))));
                ways.Add((ScriptsOut, ("ban", n == 1 ? T("Leave it out") : T("Leave them out"), n == 1 ? T("It stays as it is, outside the merge") : T("They stay as they are, outside the merge"))));
                // (a way this merge does not offer, a separate package of one, keeps the mod as it is)
                if (!ways.Any(w => w.How == scriptWay)) { scriptWay = ScriptsOut; Changed(0); }
                scriptHost.Children.Add(new TextBlock { Text = n == 1 ? T("1 script mod") : T("{0} script mods", n), FontSize = 14, FontWeight = FontWeights.SemiBold });
                scriptHost.Children.Add(ChoiceList([.. ways.Select(w => w.Row)], ways.FindIndex(w => w.How == scriptWay), k =>
                {
                    scriptWay = ways[k].How;
                    _settings.MergeScripts = scriptWay;
                    _settings.Save();
                    Changed(0);
                }));
                scriptHost.Visibility = Visibility.Visible;
            }
            // (the first time there is something to choose, the dialog starts on it)
            if (!hadChoices && (scriptMods > 0 || choices.Rows.Any(r => r.Meets is not null))) { hadChoices = true; step = 1; Fill(); return; }
            Steps();
            partsRow.Visibility = parts || bytes > ModMerge.PartBytes ? Visibility.Visible : Visibility.Collapsed;
        }

        // the first step's conflicts: each group of mods that change the same things, as a choice of the one that counts
        // (it goes on top of the others in the order; they still go in for the rest) or of leaving them all out
        void Clashes()
        {
            var rows = choices.Rows.ToList();
            var byRel = rows.ToDictionary(r => r.Mod.Rel, StringComparer.OrdinalIgnoreCase);
            var groups = new List<List<MergeChoice>>();
            var seen = new HashSet<MergeChoice>();
            foreach (var r in rows.Where(r => r.Meets is not null && !r.Scripts))
            {
                if (!seen.Add(r)) continue;
                var g = new List<MergeChoice> { r };
                for (var i = 0; i < g.Count; i++)
                    foreach (var k in g[i].Meets!.With.Keys)
                        if (byRel.TryGetValue(k, out var o) && !o.Scripts && seen.Add(o)) g.Add(o);
                groups.Add(g.OrderBy(rows.IndexOf).ToList());
            }
            // (built again only when what it shows changes: a choice keeps the keyboard where it is)
            var key = string.Join("|", groups.Select(g => string.Join(",", g.Select(x => x.Mod.Rel + (x.In ? "+" : "-")))));
            if (key == clashKey) return;
            clashKey = key;
            clashHost.Children.Clear();
            clashHost.Visibility = groups.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            foreach (var g in groups)
            {
                string Plain(MergeChoice x) => Path.GetFileNameWithoutExtension(x.Mod.Name);
                var things = g.Max(x => x.Meets!.Resources);
                var head = g.Count == 2 ? T("{0} and {1} change the same {2} things", Plain(g[0]), Plain(g[1]), things) : T("{0} mods change the same things", g.Count);
                var items = g.Select(x => ("package", Plain(x), T("Counts where they overlap; the others go in for the rest"))).ToList();
                items.Add(("ban", g.Count == 2 ? T("Leave both out") : T("Leave them all out"), g.Count == 2 ? T("They stay as they are, outside the merge") : T("They stay as they are, outside the merge")));
                var on = g.All(x => !x.In) ? g.Count : Math.Max(0, g.FindIndex(x => x.In));
                var part = new StackPanel { Spacing = Design.Space.SectionToBody };
                part.Children.Add(new StackPanel { Spacing = Design.Space.TitleToSub, Children = {
                    new TextBlock { Text = head, FontSize = 14, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap },
                    Muted(T("Only one can count where they overlap.")) } });
                part.Children.Add(ChoiceList(items, on, k =>
                {
                    foreach (var x in g) x.Pick = k < g.Count ? true : false;
                    if (k < g.Count)
                    {
                        // (the one picked goes right above the first of its group)
                        var top = g.Min(x => choices.Rows.IndexOf(x));
                        choices.Rows.Move(choices.Rows.IndexOf(g[k]), top);
                    }
                    clashKey = null;
                    Changed(0);
                }));
                clashHost.Children.Add(part);
            }
        }

        void Rows()
        {
            foreach (var v in views.Where(v => v.Row is not null)) Show(v);
        }

        // ---- a row ----
        (string Text, string Brush) Info(MergeChoice r)
        {
            static string Plain(string file) => Path.GetFileNameWithoutExtension(file);
            if (r.Why is { } why) return (T(why.Key, why.Args), "ApexWarningBrush");
            if (r.Meets is not { } meets) return (r.Pick == false ? T("Stays out of the merge") : r.Scripts ? T("In the package of script mods") : T("No conflict") + " · " + ModRow.SizeText(r.Mod.Size), "ApexMutedBrush");
            var several = meets.With.Count + meets.Outside.Count > 1;
            var others = meets.With.OrderByDescending(w => w.Value).Select(w => several ? $"{Plain(w.Key)} ({w.Value})" : Plain(w.Key)).Concat(meets.Outside).ToList();
            var who = string.Join(", ", others.Take(3)) + (others.Count > 3 ? " " + T("and {0} more", others.Count - 3) : "");
            var with = meets.Resources == 1 ? T("Conflicts with {0} in 1 resource.", who) : T("Conflicts with {0} in {1} resources.", who, meets.Resources);
            if (r.Pick == false) return (T("Stays out of the merge") + ". " + with, "ApexMutedBrush");
            var share = r.Share is not { } s || s is { Kept: 0, Replaced: 0 } ? "" : " " + (s.Replaced == 0 ? T("This mod's copy is used.") : s.Kept == 0 ? T("Another mod's copy is used, and the rest of this one goes in.") : T("This mod's copy is used in {0}, another mod's in {1}.", s.Kept, s.Replaced));
            // (one that stays out of the merge is outside it: which copy the game uses is then up to the load order)
            var beside = meets.With.Keys.Where(k => choices.Rows.FirstOrDefault(x => x.Mod.Rel.Equals(k, StringComparison.OrdinalIgnoreCase)) is not { In: true, Why: null }).Select(Plain).Concat(meets.Outside).Take(3).ToList();
            return (with + share + (beside.Count == 0 ? "" : " " + T("It also conflicts with {0} outside the merge, and merging can change which one the game uses.", string.Join(", ", beside))),
                r.Share is { Replaced: > 0 } || beside.Count > 0 ? "ApexWarningBrush" : "ApexSuccessBrush");
        }

        void Show(MergeRowView v)
        {
            var r = v.Row!;
            var at = choices.Rows.IndexOf(r);
            if (at < 0) return; // (on its way to another place)
            var name = Path.GetFileNameWithoutExtension(r.Mod.Name);
            var (info, brush) = Info(r);
            v.Number.Text = (at + 1).ToString();
            v.Name.Text = name;
            v.Info.Text = info;
            v.Info.Foreground = Res(brush);
            v.Root.Opacity = r.Pick == false || r.Why is not null ? 0.7 : 1;
            v.PutIn.Content = r.Pick == false ? T("Put back") : T("Include");
            v.PutIn.Visibility = r.In ? Visibility.Collapsed : Visibility.Visible;
            v.LeaveOut.Visibility = r.Meets is not null && r.Pick != false ? Visibility.Visible : Visibility.Collapsed;
            v.Acts.Visibility = v.PutIn.Visibility == Visibility.Visible || v.LeaveOut.Visibility == Visibility.Visible ? Visibility.Visible : Visibility.Collapsed;
            v.Up.IsEnabled = at > 0;
            v.Down.IsEnabled = at < choices.Rows.Count - 1;
            AutomationProperties.SetName(v.PutIn, $"{v.PutIn.Content}: {name}");
            AutomationProperties.SetName(v.LeaveOut, $"{T("Leave out")}: {name}");
            AutomationProperties.SetName(v.Up, T("Move {0} up", name));
            AutomationProperties.SetName(v.Down, T("Move {0} down", name));
            if (v.Item is { } item) AutomationProperties.SetName(item, $"{at + 1}. {name}. {info}");
        }

        MergeRowView Make(Grid root)
        {
            var v = new MergeRowView(root);
            // (the button pressed leaves the row: the keyboard stays on the one that took its place)
            void Set(bool? pick)
            {
                if (v.Row is not { } r) return;
                r.Pick = pick == true && r.Meets is null ? null : pick;
                Changed(0);
                (v.LeaveOut.Visibility == Visibility.Visible ? v.LeaveOut : v.PutIn).Focus(FocusState.Programmatic);
            }
            v.PutIn.Click += (_, _) => Set(true);
            v.LeaveOut.Click += (_, _) => Set(false);
            v.Up.Click += (_, _) => Move(v.Row, -1, x => x.Up);
            v.Down.Click += (_, _) => Move(v.Row, 1, x => x.Down);
            views.Add(v);
            return v;
        }

        void Move(MergeChoice? r, int by, Func<MergeRowView, Button>? press)
        {
            var i = r is null ? -1 : choices.Rows.IndexOf(r);
            if (i < 0 || i + by < 0 || i + by >= choices.Rows.Count) return;
            choices.Rows.Move(i, i + by);
            list.SelectedItem = r;
            Changed(300);
            list.ScrollIntoView(r);
            FrameworkElementAutomationPeer.FromElement(list)?.RaiseNotificationEvent(AutomationNotificationKind.ActionCompleted, AutomationNotificationProcessing.MostRecent,
                T("{0} is now number {1}", Path.GetFileNameWithoutExtension(r!.Mod.Name), i + by + 1), "merge-order");
            // (the row is in another container now: the keyboard follows it)
            DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () =>
            {
                if (closed || list.ContainerFromItem(r) is not ListViewItem item) return;
                if (press is not null && views.FirstOrDefault(v => ReferenceEquals(v.Row, r)) is { } v)
                    (press(v).IsEnabled ? press(v) : v.Up.IsEnabled ? v.Up : v.Down).Focus(FocusState.Programmatic);
                else item.Focus(FocusState.Keyboard);
            });
        }

        list.ContainerContentChanging += (_, e) =>
        {
            if (e.ItemContainer?.ContentTemplateRoot is not Grid root) return;
            var v = views.FirstOrDefault(x => x.Root == root);
            if (e.InRecycleQueue) { if (v is not null) v.Row = null; return; }
            v ??= Make(root);
            (v.Row, v.Item) = ((MergeChoice)e.Item, e.ItemContainer);
            Show(v);
            e.Handled = true;
        };
        list.DragItemsCompleted += (_, _) => Changed(100);
        // Alt+Up and Alt+Down move the row; Enter on a row is not the dialog's Merge
        list.PreviewKeyDown += (_, e) =>
        {
            var alt = Microsoft.UI.Input.InputKeyboardSource.GetKeyStateForCurrentThread(VirtualKey.Menu).HasFlag(Windows.UI.Core.CoreVirtualKeyStates.Down);
            if (!alt || e.Key is not (VirtualKey.Up or VirtualKey.Down) || list.SelectedItem is not MergeChoice r) return;
            e.Handled = true;
            Move(r, e.Key == VirtualKey.Up ? -1 : 1, null);
        };
        list.KeyDown += (_, e) => { if (e.Key == VirtualKey.Enter && e.OriginalSource is ListViewItem) e.Handled = true; };
        box.TextChanged += (_, _) => Changed(400);
        // (never a merge that is not the one on screen)
        d.PrimaryButtonClick += (_, e) =>
        {
            if (step == 1) { e.Cancel = true; step = 2; Fill(); return; }
            if (Ready()) return;
            e.Cancel = true;
            Changed(0);
        };
        d.SecondaryButtonClick += (_, e) => { e.Cancel = true; step = 1; Fill(); };

        Steps();
        Safe(Replan());
        var answer = await ShowDialog(d);
        closed = true;
        timer.Stop();
        if (answer != ContentDialogResult.Primary || !Ready()) return null;
        var jobs = plans.Select(p => new MergeJob(Path.GetFileName(p.TargetRel), p.OutputBytes, (progress, ct) => ModMerge.Run(p, progress, ct), () => p.LogPath)).ToList();
        if (scripts is { } own)
        {
            // (planned again, from the mods shown, once the first merge is in place: only then is their order against it
            // known, and a mod that conflicts with it and was not put in stays out)
            var (from, put) = (own.Inputs.ToList(), choices.Rows.Where(r => r.Pick == true).Select(r => r.Mod.Rel).ToList());
            MergePlan? late = null;
            jobs.Add(new MergeJob(Path.GetFileName(own.TargetRel), own.OutputBytes, (progress, ct) =>
            {
                late = ModMerge.Plan(docs, from, own.Name, folder, true, put);
                if (late.Refusals.FirstOrDefault() is { } no) throw new SetupException(no.Key, no.Args);
                return ModMerge.Run(late, progress, ct);
            }, () => late?.LogPath));
        }
        return jobs;
    }

    // a row of the merge dialog: its parts, made once for each container and filled for the mod it shows
    sealed class MergeRowView
    {
        public Grid Root { get; }
        public TextBlock Number { get; } = new() { FontSize = 12, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center, TextAlignment = TextAlignment.Right };
        public TextBlock Name { get; } = new() { FontSize = 13, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
        public TextBlock Info { get; } = new() { FontSize = 12, TextWrapping = TextWrapping.Wrap };
        public StackPanel Acts { get; } = new() { Orientation = Orientation.Horizontal, Spacing = 16 };
        public HyperlinkButton PutIn { get; } = new() { Padding = new Thickness(0, 3, 0, 3), FontSize = 12 };
        public HyperlinkButton LeaveOut { get; } = new() { Content = T("Leave out"), Padding = new Thickness(0, 3, 0, 3), FontSize = 12 };
        public Button Up { get; } = IconButton("chevron-down", T("Move up"));
        public Button Down { get; } = IconButton("chevron-down", T("Move down"));
        public MergeChoice? Row { get; set; }
        public FrameworkElement? Item { get; set; }

        public MergeRowView(Grid root)
        {
            Root = root;
            root.ColumnSpacing = 8;
            foreach (var w in new[] { GridLength.Auto, new GridLength(26), new GridLength(1, GridUnitType.Star), GridLength.Auto, GridLength.Auto }) root.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
            var up = (FrameworkElement)Up.Content;
            up.RenderTransformOrigin = new Windows.Foundation.Point(0.5, 0.5);
            up.RenderTransform = new RotateTransform { Angle = 180 };
            Acts.Children.Add(PutIn);
            Acts.Children.Add(LeaveOut);
            var text = new StackPanel { Spacing = 1, VerticalAlignment = VerticalAlignment.Center };
            foreach (var e in new UIElement[] { Name, Info, Acts }) text.Children.Add(e);
            var grip = Lucide.Icon("grip-vertical", 14, Res("ApexIconMutedBrush"));
            grip.VerticalAlignment = VerticalAlignment.Center;
            var col = 0;
            foreach (var e in new[] { grip, Number, text, Up, Down }) { Grid.SetColumn(e, col++); root.Children.Add(e); }
        }
    }

    // ---------- newer versions of merged mods ----------

    List<MergeUpdate> _mergeNews = []; // the ones not put off with Later
    string _mergeNewsOf = "";
    (List<MergeUpdate> Updates, string Lang, bool Light)? _mergeBarShows;
    bool _mergeBarHooked;

    // The bar over the list: which mods have a newer file and which merge still uses the old one. A message on the Mods bar
    // or a hunt comes first: it shows when they are gone.
    void ShowMergeUpdates()
    {
        if (!_mergeBarHooked)
        {
            _mergeBarHooked = true;
            ModsInfo.RegisterPropertyChangedCallback(InfoBar.IsOpenProperty, (_, _) => ShowMergeUpdates());
        }
        var ups = _mergeNewsOf == Docs ? _mergeNews : [];
        var show = ups.Count > 0 && !ModsInfo.IsOpen && ModHunt.Current() is null;
        ModMergeBar.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        // (said already: a button in it may have the keyboard)
        if (!show || _mergeBarShows is { } was && ReferenceEquals(was.Updates, ups) && was.Lang == Lang && was.Light == _light) return;
        _mergeBarShows = (ups, Lang, _light);

        static string Plain(string file) => Path.GetFileNameWithoutExtension(file);
        var merges = ups.GroupBy(u => u.Merged.Rel, StringComparer.OrdinalIgnoreCase).Select(g => Plain(g.First().Merged.Name)).ToList();
        var names = string.Join(", ", merges.Take(3)) + (merges.Count > 3 ? " " + T("and {0} more", merges.Count - 3) : "");
        var title = ups.Count == 1 ? T("New version of {0}", Plain(ups[0].Original.Rel)) : T("New versions of {0} mods", ups.Count);
        var text = merges.Count > 1 ? T("The merges {0} still use the old ones.", names) : ups.Count == 1 ? T("The merge {0} still uses the old one.", names) : T("The merge {0} still uses the old ones.", names);

        var say = new TextBlock { TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center, FontSize = 13 };
        say.Inlines.Add(new Microsoft.UI.Xaml.Documents.Run { Text = title + " ", FontWeight = FontWeights.SemiBold });
        say.Inlines.Add(new Microsoft.UI.Xaml.Documents.Run { Text = text, Foreground = Res("ApexSoftTextBrush") });
        if (ups.Count > 1) ToolTipService.SetToolTip(say, string.Join("\n", ups.Take(20).Select(u => $"{Plain(u.Newer.Name)} ({Plain(u.Merged.Name)})")));
        var dot = new Microsoft.UI.Xaml.Shapes.Ellipse { Width = 8, Height = 8, Fill = Res("ApexWarningBrush"), VerticalAlignment = VerticalAlignment.Center };
        var acts = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        acts.Children.Add(Button(merges.Count == 1 ? T("Update merge") : T("Update merges"), () => Safe(UpdateMergesAsync(ups)), accent: true));
        acts.Children.Add(Button(T("Later"), () =>
        {
            ModViewPrefs.MergeLater = [.. ModViewPrefs.MergeLater, .. ups.Select(u => ModViewPrefs.LaterKey(u.Newer))];
            _mergeNews = [];
            ShowMergeUpdates();
        }));
        var g = new Grid { ColumnSpacing = 12 };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        foreach (var h in new[] { GridLength.Auto, GridLength.Auto }) g.RowDefinitions.Add(new RowDefinition { Height = h });
        Grid.SetColumn(say, 1);
        foreach (var e in new FrameworkElement[] { dot, say, acts }) g.Children.Add(e);
        // the buttons beside the text, or under it in a narrow list
        void Place(double width)
        {
            var narrow = width < 560;
            g.RowSpacing = narrow ? 10 : 0; // (one line: the empty second row adds no gap under it)
            Grid.SetRow(acts, narrow ? 1 : 0);
            Grid.SetColumn(acts, narrow ? 1 : 2);
            Grid.SetColumnSpan(acts, narrow ? 2 : 1);
            Grid.SetColumnSpan(say, narrow ? 2 : 1);
        }
        Place(ModMergeBar.ActualWidth);
        g.SizeChanged += (_, e) => Place(e.NewSize.Width);
        ModMergeBar.Child = g;
    }

    // each merge with its newer mods, as one checked change per merge; the first that fails stops the rest
    async Task UpdateMergesAsync(List<MergeUpdate> updates)
    {
        var docs = Docs;
        if (_mergeNewsOf != docs || AskLeaveMerge(() => Safe(UpdateMergesAsync(updates)))) return;
        updates = updates.Select(u => ModMerge.Now(docs, u, _mods)).OfType<MergeUpdate>().ToList();
        if (updates.Count == 0) { await ModsAgain(); return; } // (the bar was old: the list says what there is now)
        var jobs = updates.GroupBy(u => u.Merged.Rel, StringComparer.OrdinalIgnoreCase).Select(g =>
        {
            MergeEditPlan? plan = null;
            return new MergeJob(g.First().Merged.Name, g.First().Merged.Size, (progress, ct) =>
            {
                var edit = new MergeEdit();
                foreach (var u in g) edit.Replace[u.Original.Rel] = u.Newer;
                plan = ModMerge.PlanEdit(docs, g.First().Merged, edit);
                if (plan.Plan is null) throw new SetupException("There is nothing to update."); // (a merge of one mod would be undone, not updated)
                return ModMerge.Run(plan, progress, ct).Remerged!;
            }, () => plan?.Plan?.LogPath);
        }).ToList();
        string Title(List<MergeResult> r) => r.Count == 1 ? T("Merge {0} updated", Path.GetFileNameWithoutExtension(r[0].Merged.Name)) : T("{0} merges updated", r.Count);
        var (done, error) = await MergeRunDialog(jobs, Title);
        if (done.Count > 0)
            SetInfo(ModsInfo, error is null ? InfoBarSeverity.Success : InfoBarSeverity.Warning, Title(done),
                (error is null ? "" : T("The other merges were not updated.") + " ") + T("The old versions went to the Recycle Bin.") + " " + T("Something missing in the game? Clear its caches."),
                T("Clear game caches"), async () => await ClearCachesAfterMerge());
        await ModsAgain();
    }
}
